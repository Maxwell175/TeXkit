/* test_memory_provider.c - end-to-end exercise of the in-memory io provider
 * (texkit-std) against the REAL de-globalized XeTeX engine:
 *   - serve a self-contained shipout job from RAM (no filesystem, no format);
 *   - the draw seam fires (>=1 page, >=1 node from the rule);
 *   - the captured .xdv output is non-empty and begins with the XDV `pre`
 *     opcode (0xF7 = 247), proving real bytes flowed back through the seam;
 *   - a bogus format name fails with the real engine's actual status. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_std.h"
#include "test_util.h"
#include <string.h>

static int g_pages = 0, g_nodes = 0, g_logs = 0;

static texkit_draw_flow TEXKIT_CALL on_begin(void *u, const texkit_page_info *p) {
    (void)u; (void)p; ++g_pages; return TEXKIT_DRAW_CONTINUE;
}
static texkit_draw_flow TEXKIT_CALL on_node(void *u, const texkit_draw_node *n) {
    (void)u; (void)n; ++g_nodes; return TEXKIT_DRAW_CONTINUE;
}
static void TEXKIT_CALL on_log(void *u, const texkit_diag *d) {
    (void)u; (void)d; ++g_logs;
}

int main(void) {
    /* ---- positive: a real shipout job round-trips through the mem seam ---- */
    {
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_PAGE);
        texkit_draw_hooks draw;
        texkit_log_sink   log;
        texkit_config cfg;
        texkit_run_options opt;
        texkit_engine *e;
        const void *xdv;
        size_t xdv_len = 0;

        TEXKIT_INIT_STRUCT(draw);
        draw.begin_page = on_begin;
        draw.emit_node  = on_node;
        TEXKIT_INIT_STRUCT(log);
        log.emit = on_log;

        TEXKIT_INIT_STRUCT(cfg);
        cfg.io   = &io;
        cfg.draw = &draw;
        cfg.log  = &log;

        e = texkit_create(&cfg, NULL);
        CHECK(e != NULL);

        texkit_test_opts(&opt);
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);
        CHECK(g_pages >= 1);
        CHECK(g_nodes >= 1);                 /* the shipped rule node */
        /* A log sink is wired (and counted in g_logs) but the real engine emits
         * no log events for this minimal job, so we do NOT require it to fire --
         * only that wiring it is harmless and the run still completes OK. */
        (void)g_logs;

        /* The captured .xdv (job "j") is non-empty and starts with the XDV
         * preamble opcode `pre` (0xF7 = 247) -- real output flowed back. */
        xdv = texkit_std_mem_output(mem, "j.xdv", &xdv_len);
        CHECK(xdv != NULL);
        CHECK(xdv_len > 0);
        if (xdv && xdv_len > 0) {
            CHECK_EQ_INT(((const unsigned char *)xdv)[0], 0xF7);
        }

        texkit_destroy(e);
        texkit_std_mem_free(mem);
    }

    /* ---- negative: a bogus format name fails. The real engine tries to build
     * the format and aborts with a TeX fatal (NOT a clean TEXKIT_ERR_FORMAT),
     * which leaves the engine destroy-only -- so use a fresh engine. ---- */
    {
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
        texkit_config cfg;
        texkit_run_options opt;
        texkit_engine *e;
        texkit_status st;

        TEXKIT_INIT_STRUCT(cfg);
        cfg.io = &io;
        e = texkit_create(&cfg, NULL);
        CHECK(e != NULL);

        texkit_test_opts(&opt);
        opt.format_name.data = (const unsigned char *)"texkit-no-such.fmt";
        opt.format_name.len  = 18;

        st = texkit_run(e, &opt);
        CHECK(texkit_status_is_error(st));
        CHECK_EQ_INT(st, TEXKIT_ERR_TEX_FATAL);   /* real engine: fatal, not clean FORMAT */

        texkit_destroy(e);
        texkit_std_mem_free(mem);
    }

    return TEST_REPORT("memory_provider");
}
