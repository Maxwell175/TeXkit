/* std_io_memory.c - Layer-4 in-memory file provider. Resolves inputs from a
 * registered set and captures outputs in RAM. Zero filesystem: backs a
 * sandbox, an editor's live buffers, or the test suite. Demonstrates the
 * Tectonic-style per-handle vtable + exactly-one-close lifetime. */
#include "texkit/texkit_std.h"
#include <stdlib.h>
#include <string.h>

typedef struct mem_input {
    char         *name; size_t name_len;
    texkit_kind   kind;
    unsigned char *data; size_t len;   /* owned copy of the registered bytes */
} mem_input;

typedef struct mem_output {
    char          *name; size_t name_len;
    unsigned char *data; size_t len, cap; /* growable capture buffer */
} mem_output;

struct texkit_std_mem {
    mem_input  *inputs;  size_t in_count,  in_cap;
    mem_output **outputs; size_t out_count, out_cap; /* ptr array: stable addrs */
};

/* ---- read-side handle (snapshots data+len; stable across provider growth) - */
typedef struct mem_in_handle {
    const unsigned char *data; size_t len, pos;
} mem_in_handle;

static texkit_status TEXKIT_CALL in_read(texkit_input_handle *h, unsigned char *dst,
                                         size_t len, size_t *out_read) {
    mem_in_handle *s = (mem_in_handle *)h;
    size_t avail = s->len - s->pos;
    size_t n = len < avail ? len : avail;
    if (n) memcpy(dst, s->data + s->pos, n);
    s->pos += n;
    if (out_read) *out_read = n;
    return (s->pos >= s->len) ? TEXKIT_END_OF_INPUT : TEXKIT_OK;
}
static texkit_status TEXKIT_CALL in_seek(texkit_input_handle *h, texkit_off offset,
                                         texkit_seek whence, texkit_off *out_pos) {
    mem_in_handle *s = (mem_in_handle *)h;
    texkit_off base = (whence == TEXKIT_SEEK_CUR) ? (texkit_off)s->pos
                    : (whence == TEXKIT_SEEK_END) ? (texkit_off)s->len
                    : 0;
    texkit_off np = base + offset;
    if (np < 0 || np > (texkit_off)s->len) return TEXKIT_ERR_IO;
    s->pos = (size_t)np;
    if (out_pos) *out_pos = np;
    return TEXKIT_OK;
}
static texkit_off TEXKIT_CALL in_size(texkit_input_handle *h) {
    return (texkit_off)((mem_in_handle *)h)->len;
}
static texkit_status TEXKIT_CALL in_close(texkit_input_handle *h) {
    free(h);                                  /* frees the snapshot, not data */
    return TEXKIT_OK;
}
static const texkit_input_vtable in_vtable = { in_read, in_seek, in_size, in_close };

/* ---- write-side handle is the mem_output entry itself (stable pointer) ---- */
static texkit_status TEXKIT_CALL out_write(texkit_output_handle *h,
                                           const unsigned char *src, size_t len) {
    mem_output *o = (mem_output *)h;
    if (len == 0) return TEXKIT_OK;   /* avoid memcpy(NULL,_,0) UB on never-grown out */
    if (len > o->cap - o->len) {
        size_t need = o->len + len;
        size_t cap = o->cap ? o->cap : 256;
        unsigned char *grown;
        while (cap < need) cap *= 2;
        grown = (unsigned char *)realloc(o->data, cap);
        if (!grown) return TEXKIT_ERR_OUT_OF_MEMORY;
        o->data = grown; o->cap = cap;
    }
    memcpy(o->data + o->len, src, len);
    o->len += len;
    return TEXKIT_OK;
}
static texkit_status TEXKIT_CALL out_close(texkit_output_handle *h) {
    (void)h;                  /* entry persists in the provider for retrieval */
    return TEXKIT_OK;
}
static const texkit_output_vtable out_vtable = { out_write, NULL, out_close };

/* ---- lookups ---- */
static mem_input *find_input(texkit_std_mem *m, const char *name, size_t nlen,
                             texkit_kind kind, int kind_strict) {
    size_t i;
    for (i = 0; i < m->in_count; ++i) {
        mem_input *e = &m->inputs[i];
        if (e->name_len == nlen && memcmp(e->name, name, nlen) == 0) {
            if (!kind_strict || e->kind == kind) return e;
        }
    }
    return NULL;
}
static mem_output *find_output(texkit_std_mem *m, const char *name, size_t nlen) {
    size_t i;
    for (i = 0; i < m->out_count; ++i)
        if (m->outputs[i]->name_len == nlen &&
            memcmp(m->outputs[i]->name, name, nlen) == 0)
            return m->outputs[i];
    return NULL;
}

/* ---- provider callbacks ---- */
static texkit_status TEXKIT_CALL prov_input_open(void *ud, const char *name,
        size_t name_len, texkit_kind kind, int is_gz, int must_exist,
        texkit_open_result *out) {
    texkit_std_mem *m = (texkit_std_mem *)ud;
    mem_input *e;
    mem_in_handle *h;
    (void)is_gz; (void)must_exist;
    out->found = 0; out->handle = NULL; out->vtable = NULL;
    out->size_hint = -1; out->resolved_name = NULL; out->resolved_name_len = 0;
    /* exact (name,kind) first, then a lenient name-only match */
    e = find_input(m, name, name_len, kind, 1);
    if (!e) e = find_input(m, name, name_len, kind, 0);
    if (!e) return TEXKIT_OK;                         /* absent, fine */
    h = (mem_in_handle *)malloc(sizeof(*h));
    if (!h) return TEXKIT_ERR_OUT_OF_MEMORY;          /* host-internal failure */
    h->data = e->data; h->len = e->len; h->pos = 0;
    out->found = 1;
    out->handle = (texkit_input_handle *)h;
    out->vtable = &in_vtable;
    out->size_hint = (texkit_off)e->len;
    out->resolved_name = e->name;
    out->resolved_name_len = e->name_len;
    return TEXKIT_OK;
}

static texkit_status TEXKIT_CALL prov_output_open(void *ud, const char *name,
        size_t name_len, texkit_kind kind, int is_primary,
        texkit_output_open_result *out) {
    texkit_std_mem *m = (texkit_std_mem *)ud;
    mem_output *o;
    (void)kind; (void)is_primary;
    out->accepted = 0; out->handle = NULL; out->vtable = NULL;

    o = find_output(m, name, name_len);
    if (o) {
        o->len = 0;                                   /* truncate on reopen */
    } else {
        mem_output *ne;
        if (m->out_count == m->out_cap) {
            size_t nc = m->out_cap ? m->out_cap * 2 : 4;
            mem_output **grown = (mem_output **)realloc(m->outputs, nc * sizeof(*grown));
            if (!grown) return TEXKIT_ERR_OUT_OF_MEMORY;
            m->outputs = grown; m->out_cap = nc;
        }
        ne = (mem_output *)calloc(1, sizeof(*ne));
        if (!ne) return TEXKIT_ERR_OUT_OF_MEMORY;
        ne->name = (char *)malloc(name_len + 1);
        if (!ne->name) { free(ne); return TEXKIT_ERR_OUT_OF_MEMORY; }
        memcpy(ne->name, name, name_len); ne->name[name_len] = '\0';
        ne->name_len = name_len;
        m->outputs[m->out_count++] = ne;
        o = ne;
    }
    out->accepted = 1;
    out->handle = (texkit_output_handle *)o;
    out->vtable = &out_vtable;
    return TEXKIT_OK;
}

/* ---- public API ---- */
texkit_std_mem *TEXKIT_CALL texkit_std_mem_new(void) {
    return (texkit_std_mem *)calloc(1, sizeof(texkit_std_mem));
}

void TEXKIT_CALL texkit_std_mem_free(texkit_std_mem *m) {
    size_t i;
    if (!m) return;
    for (i = 0; i < m->in_count; ++i) { free(m->inputs[i].name); free(m->inputs[i].data); }
    free(m->inputs);
    for (i = 0; i < m->out_count; ++i) { free(m->outputs[i]->name); free(m->outputs[i]->data); free(m->outputs[i]); }
    free(m->outputs);
    free(m);
}

int TEXKIT_CALL texkit_std_mem_add_input(texkit_std_mem *m, const char *name,
                                         texkit_kind kind, const void *data, size_t len) {
    size_t nlen;
    mem_input *e;
    unsigned char *copy;
    if (!m || !name) return -1;
    nlen = strlen(name);

    e = find_input(m, name, nlen, kind, 1);
    copy = (unsigned char *)malloc(len ? len : 1);
    if (!copy) return -1;
    if (data && len) memcpy(copy, data, len);

    if (e) {                                          /* replace */
        free(e->data);
        e->data = copy; e->len = len;
        return 0;
    }
    if (m->in_count == m->in_cap) {
        size_t nc = m->in_cap ? m->in_cap * 2 : 8;
        mem_input *grown = (mem_input *)realloc(m->inputs, nc * sizeof(*grown));
        if (!grown) { free(copy); return -1; }
        m->inputs = grown; m->in_cap = nc;
    }
    e = &m->inputs[m->in_count];
    e->name = (char *)malloc(nlen + 1);
    if (!e->name) { free(copy); return -1; }
    memcpy(e->name, name, nlen + 1);
    e->name_len = nlen;
    e->kind = kind;
    e->data = copy; e->len = len;
    m->in_count++;
    return 0;
}

const void *TEXKIT_CALL texkit_std_mem_output(texkit_std_mem *m, const char *name,
                                              size_t *out_len) {
    mem_output *o;
    if (out_len) *out_len = 0;
    if (!m || !name) return NULL;
    o = find_output(m, name, strlen(name));
    if (!o) return NULL;
    if (out_len) *out_len = o->len;
    return o->data ? o->data : (const unsigned char *)"";
}

texkit_io_provider TEXKIT_CALL texkit_std_mem_provider(texkit_std_mem *m) {
    texkit_io_provider p;
    memset(&p, 0, sizeof(p));
    p.struct_size    = sizeof(p);
    p.struct_version = TEXKIT_VERSION;
    p.userdata       = m;
    p.input_open     = prov_input_open;
    p.output_open    = prov_output_open;
    return p;
}
