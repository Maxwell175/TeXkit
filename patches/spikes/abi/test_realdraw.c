/* test_realdraw.c -- the real draw-seam capstone: typeset a real document with
 * cmr10 and assert that the engine's shipout drives the TeXkit DRAW seam
 * (texkit-rec.ch / the hand-inserted xetex0.c hooks) -- real pages, real glyph
 * nodes with real coordinates, real font declaration.
 *
 * Run 1: texkit_run(no format) on mini.tex -> \font\rm=cmr10 + \dump => mini.fmt
 * Run 2: texkit_run(format="mini") on rdoc.tex with a DRAW seam installed:
 *        begin_page/emit_node/end_page/declare_font fire from inside ship_out.
 *
 * Needs a real texmf (cmr10.tfm) -- the runner sets it (system TeX Live). */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"

#include <stdio.h>
#include <string.h>

static texkit_bytes B(const char *s) {
    texkit_bytes b; b.data = (const unsigned char *)s; b.len = strlen(s); return b;
}

/* ---- captured draw-seam state ---- */
static int g_pages = 0, g_endpages = 0, g_nodes = 0, g_fonts = 0, g_glyphs = 0;
static int pg_w = 0, pg_h = 0;
static int first_seen = 0;
static texkit_sp first_x = 0, first_y = 0, first_at = 0;
static int32_t   first_fid = -99;
static uint32_t  first_gid = 0, first_gc = 0;
static char glyph_str[256]; static int glyph_n = 0;
static char font_name[128];

static texkit_draw_flow TEXKIT_CALL on_begin(void *u, const texkit_page_info *p) {
    (void)u; ++g_pages; pg_w = p->page_width; pg_h = p->page_height;
    return TEXKIT_DRAW_CONTINUE;
}
static texkit_draw_flow TEXKIT_CALL on_end(void *u, const texkit_page_info *p) {
    (void)u; (void)p; ++g_endpages; return TEXKIT_DRAW_CONTINUE;
}
static texkit_draw_flow TEXKIT_CALL on_node(void *u, const texkit_draw_node *n) {
    (void)u; ++g_nodes;
    if (n->kind == TEXKIT_NODE_GLYPH && n->glyph_count >= 1 && n->glyphs) {
        ++g_glyphs;
        if (!first_seen) {
            first_seen = 1;
            first_x = n->x; first_y = n->y; first_at = n->font.at_size;
            first_fid = n->font.font_id; first_gid = n->glyphs[0].glyph_id;
            first_gc = n->glyph_count;
        }
        if (glyph_n < (int)sizeof(glyph_str) - 1) {
            uint32_t g = n->glyphs[0].glyph_id;
            glyph_str[glyph_n++] = (g >= 32 && g < 127) ? (char)g : '.';
        }
    }
    return TEXKIT_DRAW_CONTINUE;
}
static void TEXKIT_CALL on_declfont(void *u, const texkit_font_ref *f, const char *ps, size_t n) {
    (void)u; (void)f; ++g_fonts;
    if (g_fonts == 1) { size_t m = n < sizeof(font_name) - 1 ? n : sizeof(font_name) - 1;
                        memcpy(font_name, ps, m); font_name[m] = 0; }
}

static int run(const char *fmt, const char *input, const char *job, int draw) {
    texkit_draw_hooks dh;
    texkit_config cfg;
    texkit_run_options opts;
    texkit_engine *e;
    texkit_status st;

    memset(&dh, 0, sizeof dh);
    dh.struct_size = sizeof dh; dh.struct_version = TEXKIT_VERSION;
    dh.begin_page = on_begin; dh.emit_node = on_node;
    dh.end_page = on_end;     dh.declare_font = on_declfont;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    if (draw) cfg.draw = &dh;

    e = texkit_create(&cfg, NULL);
    if (!e) { fprintf(stderr, "create failed\n"); return -1; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    if (fmt) opts.format_name = B(fmt);
    opts.input_name = B(input);
    opts.job_name   = B(job);
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;
    st = texkit_run(e, &opts);
    fprintf(stderr, "[draw] run(fmt=%s, job=%s) -> %d\n", fmt ? fmt : "-ini", job, (int)st);
    texkit_destroy(e);
    return (int)st;
}

int main(void) {
    int a, b, ok;
    FILE *f;
    f = fopen("/tmp/realtest/mini.tex", "w");
    fputs("\\catcode`\\{=1 \\catcode`\\}=2 \\catcode`\\#=6 \\catcode`\\^=7\n"
          "\\font\\rm=cmr10 \\rm\n\\hsize=6.5in \\vsize=9in\n\\dump\n", f);
    fclose(f);
    f = fopen("/tmp/realtest/rdoc.tex", "w");
    fputs("Hello, real XeTeX with cmr10 fonts!\\par\\end\n", f);
    fclose(f);

    a = run(NULL,   "/tmp/realtest/mini.tex", "mini", 0);   /* build mini.fmt (no draw) */
    b = run("mini", "/tmp/realtest/rdoc.tex", "rdoc", 1);   /* typeset + DRAW seam */

    fprintf(stderr,
        "[draw] pages=%d end=%d nodes=%d glyphs=%d fonts=%d  page=%dx%d sp\n"
        "[draw] first glyph: id=%u('%c') gc=%u at(%d,%d)sp font#%d @%.1fpt\n"
        "[draw] font='%s'  glyphs=\"%s\"\n",
        g_pages, g_endpages, g_nodes, g_glyphs, g_fonts, pg_w, pg_h,
        first_gid, (first_gid >= 32 && first_gid < 127) ? (char)first_gid : '?',
        first_gc, (int)first_x, (int)first_y, first_fid,
        (double)first_at / 65536.0, font_name, glyph_str);

    /* The real chain proven end-to-end: */
    ok = (a == 0 && b == 0)
       && g_pages >= 1 && g_endpages == g_pages          /* page hooks balanced */
       && g_glyphs >= 10                                 /* "Hello, real XeTeX..." */
       && g_fonts >= 1 && strstr(font_name, "cmr10")     /* real font declared */
       && first_gc == 1 && first_fid >= 0 && first_at > 0
       && first_x >= 0 && first_x < pg_w                 /* sane coords (bounds) */
       && first_y >  0 && first_y < pg_h
       && strstr(glyph_str, "Hello");                    /* real text shipped */

    fprintf(stderr, "[draw] %s\n", ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
