/* test_realdoc.c -- the real-world capstone: through the public TeXkit ABI,
 * build a format that loads a real font (cmr10), then typeset a document with
 * actual text and capture the resulting XDV (glyph geometry) in memory.
 *
 * Run 1: texkit_run(no format) on mini.tex -> \font\rm=cmr10 + \dump => mini.fmt
 * Run 2: texkit_run(format="mini") on rdoc.tex -> real glyphs, page shipped;
 *        the host output seam captures the .xdv in memory (no .xdv on disk).
 *
 * Needs a real texmf in the environment (cmr10.tfm) -- set by the runner. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"
#include "texkit/texkit_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static texkit_bytes B(const char *s) {
    texkit_bytes b; b.data = (const unsigned char *)s; b.len = strlen(s); return b;
}

/* in-memory capture of the primary .xdv */
static unsigned char *g_xdv = NULL; static size_t g_xdv_len = 0;
static texkit_status out_write(texkit_output_handle *h, const unsigned char *s, size_t n) {
    (void)h; g_xdv = realloc(g_xdv, g_xdv_len + n); memcpy(g_xdv + g_xdv_len, s, n); g_xdv_len += n; return TEXKIT_OK;
}
static texkit_status out_close(texkit_output_handle *h) { (void)h; return TEXKIT_OK; }
static const texkit_output_vtable OUTVT = { out_write, NULL, out_close };
static texkit_status out_open(void *ud, const char *name, size_t nl, texkit_kind k,
                              int prim, texkit_output_open_result *out) {
    (void)ud; (void)nl; (void)k; memset(out, 0, sizeof *out);
    if (!prim) return TEXKIT_OK;   /* capture only the primary .xdv here */
    out->accepted = 1; out->handle = (texkit_output_handle *)1; out->vtable = &OUTVT;
    fprintf(stderr, "[real] capturing '%s' (primary=%d)\n", name, prim);
    return TEXKIT_OK;
}

static int run(const char *fmt, const char *input, const char *job, int capture) {
    texkit_io_provider io;
    texkit_config cfg;
    texkit_run_options opts;
    const texkit_error *err = NULL;
    texkit_engine *e;
    texkit_status st;

    memset(&io, 0, sizeof io);
    io.struct_size = sizeof io; io.struct_version = TEXKIT_VERSION;
    if (capture) io.output_open = out_open;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    if (capture) cfg.io = &io;
    e = texkit_create(&cfg, &err);
    if (!e) { fprintf(stderr, "create failed\n"); return -1; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    if (fmt) opts.format_name = B(fmt);
    opts.input_name = B(input);
    opts.job_name   = B(job);
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;
    st = texkit_run(e, &opts);
    fprintf(stderr, "[real] run(fmt=%s, job=%s) -> %d\n", fmt ? fmt : "-ini", job, (int)st);
    texkit_destroy(e);
    return (int)st;
}

int main(void) {
    int a, b;
    FILE *f;
    f = fopen("/tmp/realtest/mini.tex", "w");
    fputs("\\catcode`\\{=1 \\catcode`\\}=2 \\catcode`\\#=6 \\catcode`\\^=7\n"
          "\\font\\rm=cmr10 \\rm\n\\hsize=6.5in \\vsize=9in\n\\dump\n", f);
    fclose(f);
    f = fopen("/tmp/realtest/rdoc.tex", "w");
    fputs("Hello, real XeTeX with cmr10 fonts!\\par\\end\n", f);
    fclose(f);

    a = run(NULL,   "/tmp/realtest/mini.tex", "mini",  0);   /* build mini.fmt */
    b = run("mini", "/tmp/realtest/rdoc.tex", "rdoc",  1);   /* typeset + capture */

    fprintf(stderr, "[real] captured %zu .xdv bytes (first byte %d = DVI pre when 247)\n",
            g_xdv_len, g_xdv_len ? g_xdv[0] : -1);
    /* A real typeset page: XDV preamble (247) and clearly more than an empty doc. */
    return (a == 0 && b == 0 && g_xdv_len > 100 && g_xdv[0] == 247) ? 0 : 1;
}
