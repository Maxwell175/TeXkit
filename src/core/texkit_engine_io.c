/* texkit_engine_io.c -- route the REAL engine's INPUT opens through the host
 * I/O seam, portably (no fopencookie/funopen -- neither exists on Windows).
 *
 * The engine (xetexdir/XeTeX_ext.c:u_open_in) calls the weak hook
 * tk_host_slurp_input() for every text-input open.  This strong definition
 * (linked only with the real engine) offers the name to the host's `io'
 * provider via the bridge and, if served, reads ALL the bytes into one malloc'd
 * buffer which the engine then reads from its UFILE cursor (and frees on close).
 * Slurping keeps the engine's read path a plain in-memory cursor on every libc.
 * A name the host declines (found == 0) returns NULL => the engine falls back to
 * the classic kpathsea + FILE* open.  Compiled only under TEXKIT_ENGINE_REAL.
 */
#ifdef TEXKIT_ENGINE_REAL
#include "texkit_internal.h"
#include "texkit_bridge.h"
#include <stdlib.h>
#include <string.h>

/* xetexd.h (via texkit_internal.h) #defines short Pascal names as function-like
   macros -- including `read'/`close' -- which collide with the input-vtable
   members below.  Drop them for our own code.  texmfmp.h (XeTeX) also redefines
   `fputs' to tk_text_fputs for the text seam; #undef it (and putc/fprintf,
   defensively) so the strong tk_text_* implementations below reach the REAL
   libc primitives instead of recursing into themselves. */
#undef read
#undef write
#undef seek
#undef close
#undef putc
#undef fputs
#undef fprintf
#include <stdarg.h>

unsigned char *
tk_host_slurp_input(const char *name, int filefmt, long *out_len)
{
    texkit_open_result o;
    texkit_status st;
    unsigned char *buf;
    size_t cap, len = 0;

    (void)filefmt;
    if (out_len) *out_len = 0;
    if (!xetex_tls_ctx || !name) return NULL;

    st = texkit_bridge_input_open(xetex_tls_ctx, name, strlen(name),
                                  TEXKIT_KIND_TEX, 0 /*is_gz*/, 0 /*must_exist*/, &o);
    if (st != TEXKIT_OK || !o.found) return NULL;   /* host declines => kpathsea */

    cap = (o.size_hint > 0) ? (size_t)o.size_hint + 1 : 8192;
    buf = (unsigned char *)malloc(cap);
    if (!buf) goto fail;

    for (;;) {
        size_t got = 0;
        texkit_status r;
        if (len == cap) {
            unsigned char *nb;
            cap *= 2;
            nb = (unsigned char *)realloc(buf, cap);
            if (!nb) { free(buf); goto fail; }
            buf = nb;
        }
        r = o.vtable->read(o.handle, buf + len, cap - len, &got);
        len += got;
        if (r == TEXKIT_END_OF_INPUT) break;
        if (r != TEXKIT_OK) { free(buf); goto fail; }
        if (got == 0) break;                         /* defensive: no progress */
    }
    if (o.vtable->close) o.vtable->close(o.handle);
    if (out_len) *out_len = (long)len;
    return buf;                                      /* engine frees on u_close */

fail:
    if (o.vtable->close) o.vtable->close(o.handle);
    return NULL;
}

/* ---- OUTPUT: capture the engine's primary .xdv, flush to the host on close.
   The engine writes through writedvi (redefined in xetex.h) which appends to
   this cookie's growable buffer; on dviclose the whole buffer is handed to the
   host output vtable.  Portable (no fopencookie); zero filesystem when the host
   keeps it in memory. */
typedef struct {
    texkit_output_handle       *handle;
    const texkit_output_vtable *vt;
    unsigned char *buf;
    size_t         len, cap;
} tk_out_cookie;

/* Offer a name to the host `output' provider under a given kind; on acceptance
   return a growable capture cookie, else NULL (=> the engine's classic disk
   path).  Shared by the primary .xdv (TEXKIT_KIND_OTHER) and the text channels
   (.log / \write / terminal). */
static tk_out_cookie *tk_open_cookie(const char *name, texkit_kind kind, int is_primary) {
    texkit_output_open_result oo;
    texkit_status st;
    tk_out_cookie *k;
    if (!xetex_tls_ctx || !name) return NULL;
    st = texkit_bridge_output_open(xetex_tls_ctx, name, strlen(name),
                                   kind, is_primary, &oo);
    if (st != TEXKIT_OK || !oo.accepted) return NULL;   /* host declines => disk */
    k = (tk_out_cookie *)malloc(sizeof *k);
    if (!k) { if (oo.vtable->close) oo.vtable->close(oo.handle); return NULL; }
    k->handle = oo.handle; k->vt = oo.vtable;
    k->buf = NULL; k->len = 0; k->cap = 0;
    return k;
}

void *tk_host_open_output(const char *name, int is_primary) {
    return tk_open_cookie(name, TEXKIT_KIND_OTHER, is_primary);
}

void tk_host_out_write(void *cookie, const unsigned char *p, unsigned long n) {
    tk_out_cookie *k = (tk_out_cookie *)cookie;
    if (!k || n == 0) return;
    if (k->len + n > k->cap) {
        size_t nc = k->cap ? k->cap * 2 : 65536;
        unsigned char *nb;
        while (nc < k->len + n) nc *= 2;
        nb = (unsigned char *)realloc(k->buf, nc);
        if (!nb) return;                 /* drop on OOM; close still flushes what we have */
        k->buf = nb; k->cap = nc;
    }
    memcpy(k->buf + k->len, p, n);
    k->len += n;
}

int tk_host_out_close(void *cookie) {
    tk_out_cookie *k = (tk_out_cookie *)cookie;
    if (!k) return 0;
    if (k->len && k->vt->write) k->vt->write(k->handle, k->buf, k->len);
    if (k->vt->flush) k->vt->flush(k->handle);
    if (k->vt->close) k->vt->close(k->handle);
    free(k->buf);
    free(k);
    return 0;
}

/* ---- TEXT OUTPUT: portable host redirection of the .log, \write streams, and
   terminal.  fixwrites emits every Pascal write/writeln to these three channels
   as tkputc/tkFputs/tkfprintf (and xetex.ch's raw fputs), which texmfmp.h routes
   to the tk_text_* funnels below; the open/close seam (open_out_or_pipe /
   close_file_or_pipe in lib/texmfmp.c) registers/unregisters host-served files.

   A host-served channel never gets a real FILE*: the engine's slot (s_logfile or
   s_writefile[k]) holds the capture cookie cast to FILE* -- a SENTINEL that libc
   never touches (the text-file-primitives audit proved nothing fflush/fseek/
   fileno's these slots; only the write funnel + aopenout/aclose, all owned here).
   The funnels dispatch on FILE* identity: a registered sentinel (or stdout when
   the host accepted the terminal) is captured into the cookie's growable buffer;
   every other FILE* (stderr, an unhooked stream, a declined channel) falls
   straight through to the real libc primitive.  Per-context (xetex_tls_ctx) state
   => fully thread-isolated; gated on s_host so a non-hosted engine is inert. */
typedef struct {
    void *log;          /* tk_out_cookie* for .log, or NULL */
    void *wr[16];       /* tk_out_cookie* per \write[0..15], or NULL */
    void *term;         /* tk_out_cookie* for the terminal, or NULL */
    int   term_state;   /* 0 = not yet offered, 1 = host-served, 2 = declined */
} tk_text_registry;

static tk_text_registry *tk_text_reg_get(xetex_context *e) {
    tk_text_registry *reg = (tk_text_registry *)e->s_tk_text;
    if (!reg) {
        reg = (tk_text_registry *)calloc(1, sizeof *reg);
        e->s_tk_text = reg;
    }
    return reg;
}

/* Cookie for FILE* f, or NULL if f is not a host-served channel.  For stdout
   this lazily offers the terminal to the host exactly once. */
static void *tk_text_route(xetex_context *e, FILE *f) {
    tk_text_registry *reg = (tk_text_registry *)e->s_tk_text;
    int k;
    if (f == stdout) {
        reg = tk_text_reg_get(e);
        if (!reg) return NULL;
        if (reg->term_state == 0) {
            reg->term = tk_open_cookie("<terminal>", TEXKIT_KIND_TERMINAL, 0);
            reg->term_state = reg->term ? 1 : 2;
        }
        return reg->term;
    }
    if (!reg) return NULL;
    if (reg->log && (FILE *)reg->log == f) return reg->log;
    for (k = 0; k < 16; ++k)
        if (reg->wr[k] && (FILE *)reg->wr[k] == f) return reg->wr[k];
    return NULL;
}

int tk_text_putc(int c, FILE *f) {
    xetex_context *e = xetex_tls_ctx;
    if (e && e->s_host) {
        void *ck = tk_text_route(e, f);
        if (ck) { unsigned char b = (unsigned char)c; tk_host_out_write(ck, &b, 1); return (unsigned char)c; }
    }
    return putc(c, f);
}

int tk_text_fputs(const char *s, FILE *f) {
    xetex_context *e = xetex_tls_ctx;
    if (e && e->s_host && s) {
        void *ck = tk_text_route(e, f);
        if (ck) { tk_host_out_write(ck, (const unsigned char *)s, (unsigned long)strlen(s)); return 0; }
    }
    return fputs(s, f);
}

int tk_text_fprintf(FILE *f, const char *fmt, ...) {
    xetex_context *e = xetex_tls_ctx;
    void *ck = (e && e->s_host) ? tk_text_route(e, f) : NULL;
    va_list ap;
    int n;
    va_start(ap, fmt);
    if (!ck) { n = vfprintf(f, fmt, ap); va_end(ap); return n; }
    {
        char buf[1024];
        va_list ap2;
        va_copy(ap2, ap);
        n = vsnprintf(buf, sizeof buf, fmt, ap);
        if (n >= 0 && (size_t)n < sizeof buf) {
            tk_host_out_write(ck, (const unsigned char *)buf, (unsigned long)n);
        } else if (n >= 0) {                       /* truncated: render exact */
            char *big = (char *)malloc((size_t)n + 1);
            if (big) {
                int n2 = vsnprintf(big, (size_t)n + 1, fmt, ap2);
                if (n2 > 0) tk_host_out_write(ck, (const unsigned char *)big, (unsigned long)n2);
                free(big);
            }
        }
        va_end(ap2);
    }
    va_end(ap);
    return n;
}

/* Open seam (from open_out_or_pipe).  Classify the channel by the slot address,
   offer it to the host, and on acceptance register the cookie and hand back a
   sentinel.  Returns 1 if handled (*f_ptr set), 0 to fall through to disk. */
int tk_text_open_seam(const char *name, FILE **f_ptr) {
    xetex_context *e = xetex_tls_ctx;
    tk_text_registry *reg;
    tk_out_cookie *ck;
    texkit_kind kind;
    int wr_index = -1, k;
    if (!e || !e->s_host || !f_ptr) return 0;
    if (f_ptr == &e->s_logfile) {
        kind = TEXKIT_KIND_LOG;
    } else {
        for (k = 0; k < 16; ++k)
            if (f_ptr == &e->s_writefile[k]) { wr_index = k; break; }
        if (wr_index < 0) return 0;            /* not a redirectable channel */
        kind = TEXKIT_KIND_WRITE_STREAM;
    }
    ck = tk_open_cookie(name, kind, 0);
    if (!ck) return 0;                         /* host declined => disk */
    reg = tk_text_reg_get(e);
    if (!reg) { tk_host_out_close(ck); return 0; }
    if (kind == TEXKIT_KIND_LOG) reg->log = ck;
    else                         reg->wr[wr_index] = ck;
    *f_ptr = (FILE *)ck;                       /* sentinel; libc never sees it */
    return 1;
}

/* Close seam (from close_file_or_pipe).  If f is a registered sentinel, flush
   and close its cookie and drop the entry; return 1.  Else 0 (real close). */
int tk_text_close_seam(FILE *f) {
    xetex_context *e = xetex_tls_ctx;
    tk_text_registry *reg;
    int k;
    if (!e || !e->s_host) return 0;
    reg = (tk_text_registry *)e->s_tk_text;
    if (!reg) return 0;
    if (reg->log && (FILE *)reg->log == f) { tk_host_out_close(reg->log); reg->log = NULL; return 1; }
    for (k = 0; k < 16; ++k)
        if (reg->wr[k] && (FILE *)reg->wr[k] == f) { tk_host_out_close(reg->wr[k]); reg->wr[k] = NULL; return 1; }
    return 0;
}

/* Teardown (from texkit_destroy): flush+close any channel still open (the
   terminal is never aclose'd by the engine) and free the registry. */
void tk_text_teardown(void) {
    xetex_context *e = xetex_tls_ctx;
    tk_text_registry *reg;
    int k;
    if (!e) return;
    reg = (tk_text_registry *)e->s_tk_text;
    if (!reg) return;
    if (reg->log) tk_host_out_close(reg->log);
    for (k = 0; k < 16; ++k) if (reg->wr[k]) tk_host_out_close(reg->wr[k]);
    if (reg->term) tk_host_out_close(reg->term);
    free(reg);
    e->s_tk_text = NULL;
}
#endif /* TEXKIT_ENGINE_REAL */
