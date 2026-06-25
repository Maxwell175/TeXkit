/* test_allocator.c - the allocator seam. Exercises:
 *   (a) a custom alloc+free WITHOUT realloc, forcing the registry to grow past
 *       capacity 8 so the emulated-realloc path runs repeatedly -> guards against
 *       a heap over-read when copying from the smaller source block, and proves
 *       alloc/free balance (no leak, no cross-allocator free);
 *   (b) an alloc-only table (free==NULL): the seam is treated as absent and the
 *       library falls back to libc for BOTH alloc and free -> the custom alloc
 *       must never be called, and teardown must not cross allocators.
 * Run under ASan to make the over-read / cross-free fatal if regressed. */
#include "texkit/texkit_engine.h"
#include "test_util.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

typedef struct { long live; long allocs; long frees; } counter;

static void *TEXKIT_CALL c_alloc(void *ud, size_t n) {
    counter *c = (counter *)ud;
    void *p = malloc(n);
    if (p) { c->live++; c->allocs++; }
    return p;
}
static void TEXKIT_CALL c_free(void *ud, void *p) {
    counter *c = (counter *)ud;
    if (p) { c->live--; c->frees++; }
    free(p);
}
static texkit_status TEXKIT_CALL noop_cmd(void *ud, texkit_command_id id,
                                          texkit_cmd_context *cc) {
    (void)ud; (void)id; (void)cc; return TEXKIT_OK;
}

int main(void) {
    /* (a) custom alloc+free, NO realloc -> emulation path on registry growth */
    {
        counter c = { 0, 0, 0 };
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
        texkit_allocator a;
        texkit_config cfg;
        texkit_engine *e;
        texkit_run_options opt;
        int i;

        TEXKIT_INIT_STRUCT(a);
        a.userdata = &c; a.alloc = c_alloc; a.free = c_free; a.realloc = NULL;
        TEXKIT_INIT_STRUCT(cfg);
        cfg.io = &io;
        cfg.allocator = &a;
        cfg.limits.main_memory = 250000;

        e = texkit_create(&cfg, NULL);
        CHECK(e != NULL);
        CHECK(c.allocs > 0);                 /* the seam was actually used */

        for (i = 0; i < 20; ++i) {           /* growths 8->16->32 via emulated realloc */
            texkit_command_def d;
            char name[16];
            int len = snprintf(name, sizeof(name), "cmd%d", i);
            memset(&d, 0, sizeof(d));
            d.name = name; d.name_len = (size_t)len; d.fn = noop_cmd;
            CHECK_EQ_INT(texkit_register_command(e, &d, NULL), TEXKIT_OK);
        }

        texkit_test_opts(&opt);
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);  /* allocates/frees through the seam */

        texkit_destroy(e);
        texkit_std_mem_free(mem);
        CHECK_EQ_INT(c.live, 0);             /* every block freed by the seam */
        CHECK_EQ_INT(c.allocs, c.frees);
    }

    /* (b) alloc-only (free==NULL): treated as absent, libc used for both */
    {
        counter c = { 0, 0, 0 };
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
        texkit_allocator a;
        texkit_config cfg;
        texkit_engine *e;
        texkit_run_options opt;

        TEXKIT_INIT_STRUCT(a);
        a.userdata = &c; a.alloc = c_alloc; a.free = NULL; a.realloc = NULL;
        TEXKIT_INIT_STRUCT(cfg);
        cfg.io = &io;
        cfg.allocator = &a;

        e = texkit_create(&cfg, NULL);
        CHECK(e != NULL);
        CHECK_EQ_INT(c.allocs, 0);           /* seam ignored (no free) -> libc */

        texkit_test_opts(&opt);
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);
        texkit_destroy(e);
        texkit_std_mem_free(mem);
        CHECK_EQ_INT(c.live, 0);
    }

    return TEST_REPORT("allocator");
}
