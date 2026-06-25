/* test_mem_io.c -- prove the REAL engine reads its source through the host I/O
 * seam, with ZERO filesystem access for the document.  A host io provider
 * serves "memdoc" from an in-memory buffer; texkit_run typesets it; the .log
 * shows the document was processed (count0=777) even though no such .tex exists
 * on disk.  This is the Phase-2.5 in-memory-input contract, now against the real
 * engine through the public ABI. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"
#include "texkit/texkit_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The document exists only here -- never on disk.  \shipout an (empty) page so
   the engine produces an .xdv, exercising the OUTPUT seam too. */
static const char DOC[] =
    "\\catcode`\\{=1 \\catcode`\\}=2\n"
    "\\count0=777\n"
    "\\message{MEMORY-DOC-count0=\\the\\count0}\n"
    "\\shipout\\hbox{}\n"
    "\\end\n";

/* Captured .xdv bytes -- the typeset output, kept entirely in memory. */
static unsigned char *g_xdv = NULL;
static size_t         g_xdv_len = 0;

static texkit_status out_write(texkit_output_handle *h, const unsigned char *src, size_t len) {
    (void)h;
    g_xdv = (unsigned char *)realloc(g_xdv, g_xdv_len + len);
    memcpy(g_xdv + g_xdv_len, src, len);
    g_xdv_len += len;
    return TEXKIT_OK;
}
static texkit_status out_close(texkit_output_handle *h) { (void)h; return TEXKIT_OK; }
static const texkit_output_vtable OUTVT = { out_write, /*flush*/ NULL, out_close };

static texkit_status mem_output_open(void *ud, const char *name, size_t name_len,
                                     texkit_kind kind, int is_primary,
                                     texkit_output_open_result *out) {
    (void)ud; (void)name_len; (void)kind;
    memset(out, 0, sizeof *out);
    /* This test is about the primary .xdv only; let the text channels (.log,
       \write, terminal -- is_primary==0) take their classic path.  test_logwrite
       exercises those. */
    if (!is_primary) return TEXKIT_OK;   /* accepted stays 0 => decline */
    out->accepted = 1;
    out->handle = (texkit_output_handle *)1;   /* opaque token; one stream here */
    out->vtable = &OUTVT;
    fprintf(stderr, "[mem-io] capturing output '%s' (primary=%d) in memory\n", name, is_primary);
    return TEXKIT_OK;
}

typedef struct { const char *p; size_t len, pos; } memh;

static texkit_status mem_read(texkit_input_handle *h, unsigned char *dst,
                              size_t len, size_t *out_read) {
    memh *m = (memh *)h;
    size_t avail = m->len - m->pos;
    size_t n = len < avail ? len : avail;
    if (n) memcpy(dst, m->p + m->pos, n);
    m->pos += n;
    *out_read = n;
    return (m->pos >= m->len) ? TEXKIT_END_OF_INPUT : TEXKIT_OK;
}
static texkit_status mem_close(texkit_input_handle *h) { free(h); return TEXKIT_OK; }

static const texkit_input_vtable MEMVT = {
    mem_read, /*seek*/ NULL, /*size*/ NULL, mem_close
};

static texkit_status mem_input_open(void *ud, const char *name, size_t name_len,
                                    texkit_kind kind, int is_gz, int must_exist,
                                    texkit_open_result *out) {
    (void)ud; (void)name_len; (void)kind; (void)is_gz; (void)must_exist;
    memset(out, 0, sizeof *out);
    /* Serve ONLY our magic name; decline everything else (xetex.pool etc.) so it
       falls through to kpathsea on disk. */
    if (name && strstr(name, "memdoc")) {
        memh *m = (memh *)malloc(sizeof *m);
        m->p = DOC; m->len = strlen(DOC); m->pos = 0;
        out->found = 1;
        out->handle = (texkit_input_handle *)m;
        out->vtable = &MEMVT;
        out->size_hint = (texkit_off)m->len;
        fprintf(stderr, "[mem-io] served '%s' from memory (%zu bytes)\n", name, m->len);
    }
    return TEXKIT_OK;
}

int main(void) {
    texkit_io_provider io;
    texkit_config cfg;
    texkit_run_options opts;
    const texkit_error *err = NULL;
    texkit_engine *e;
    texkit_status st;

    memset(&io, 0, sizeof io);
    io.struct_size = sizeof io;
    io.struct_version = TEXKIT_VERSION;
    io.input_open = mem_input_open;
    io.output_open = mem_output_open;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg;
    cfg.struct_version = TEXKIT_VERSION;
    cfg.io = &io;

    e = texkit_create(&cfg, &err);
    if (!e) { fprintf(stderr, "create failed\n"); return 2; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts;
    opts.struct_version = TEXKIT_VERSION;
    opts.input_name.data = (const unsigned char *)"memdoc"; opts.input_name.len = 6;
    opts.job_name.data   = (const unsigned char *)"memjob"; opts.job_name.len = 6;
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;

    st = texkit_run(e, &opts);
    fprintf(stderr, "[mem-io] texkit_run -> status %d\n", (int)st);
    fprintf(stderr, "[mem-io] captured %zu .xdv bytes in memory (first 4: %02x %02x %02x %02x)\n",
            g_xdv_len, g_xdv_len>0?g_xdv[0]:0, g_xdv_len>1?g_xdv[1]:0,
            g_xdv_len>2?g_xdv[2]:0, g_xdv_len>3?g_xdv[3]:0);
    texkit_destroy(e);
    /* DVI/XDV begins with the `pre' command, byte 247 (0xF7). */
    return (st == TEXKIT_OK && g_xdv_len > 0 && g_xdv[0] == 247) ? 0 : 1;
}
