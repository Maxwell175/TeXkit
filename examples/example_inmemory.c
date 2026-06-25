/* example_inmemory.c - a complete embedding host that supplies EVERYTHING from
 * memory (no filesystem) and renders shipout nodes with a custom draw backend. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_std.h"
#include <stdio.h>
#include <string.h>

static double sp2pt(texkit_sp v) { return (double)v / (double)TEXKIT_SP_PER_PT; }

static texkit_draw_flow TEXKIT_CALL begin_page(void *u, const texkit_page_info *p) {
    (void)u;
    printf("--- page %u (count0=%d, %.1f x %.1f pt) ---\n",
           p->page_index, p->tex_count0, sp2pt(p->page_width), sp2pt(p->page_height));
    return TEXKIT_DRAW_CONTINUE;
}
static texkit_draw_flow TEXKIT_CALL emit_node(void *u, const texkit_draw_node *n) {
    (void)u;
    printf("  node kind=%d at (%.1f,%.1f)pt  %.1fx%.1f+%.1f  tag=%u:%u  glyphs=%u\n",
           (int)n->kind, sp2pt(n->x), sp2pt(n->y),
           sp2pt(n->w), sp2pt(n->h), sp2pt(n->d),
           n->tag, n->tag_id, n->glyph_count);
    return TEXKIT_DRAW_CONTINUE;
}
static void TEXKIT_CALL declare_font(void *u, const texkit_font_ref *f, const char *ps, size_t n) {
    (void)u;
    printf("  font #%d @ %.1fpt = %.*s\n", f->font_id, sp2pt(f->at_size), (int)n, ps);
}

int main(void) {
    texkit_std_mem *mem = texkit_std_mem_new();
    texkit_io_provider io;
    texkit_log_sink    log = texkit_std_log_stdio();
    texkit_draw_hooks  draw;
    texkit_config      cfg;
    texkit_run_options opt;
    texkit_engine     *e;
    const char        *xdv; size_t xdv_len = 0;

    if (!mem) { fprintf(stderr, "out of memory\n"); return 1; }

    texkit_std_mem_add_input(mem, "doc.tex", TEXKIT_KIND_TEX,
                             "\\TeXkit in-memory demo\n", 23);
    io = texkit_std_mem_provider(mem);

    TEXKIT_INIT_STRUCT(draw);
    draw.begin_page   = begin_page;
    draw.emit_node    = emit_node;
    draw.declare_font = declare_font;

    TEXKIT_INIT_STRUCT(cfg);
    cfg.io   = &io;
    cfg.log  = &log;
    cfg.draw = &draw;

    e = texkit_create(&cfg, NULL);
    if (!e) { texkit_std_mem_free(mem); fprintf(stderr, "create failed\n"); return 1; }

    TEXKIT_INIT_STRUCT(opt);
    opt.input_name.data = (const unsigned char *)"doc.tex";
    opt.input_name.len  = 7;
    opt.job_name.data   = (const unsigned char *)"doc";
    opt.job_name.len    = 3;
    opt.interaction     = TEXKIT_INTERACTION_NONSTOP;

    printf("running TeXkit entirely from memory...\n");
    if (texkit_run(e, &opt) != TEXKIT_OK) {
        const texkit_error *err = texkit_engine_last_error(e);
        fprintf(stderr, "run failed: %s\n", err && err->message ? err->message : "?");
        texkit_destroy(e); texkit_std_mem_free(mem); return 1;
    }

    xdv = (const char *)texkit_std_mem_output(mem, "doc.xdv", &xdv_len);
    printf("captured doc.xdv: %zu bytes [%.*s]\n", xdv_len,
           (int)xdv_len, xdv ? xdv : "");

    texkit_destroy(e);
    texkit_std_mem_free(mem);
    return 0;
}
