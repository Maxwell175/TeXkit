/* test_inert.c - with every seam null, the engine runs a job to completion
 * producing nothing, and does so cleanly across N sequential re-runs on one
 * engine (the sequential-rerun leak harness; run under the TEXKIT_ASAN build to
 * assert no leaks/teardown faults). */
#include "texkit/texkit_engine.h"
#include "test_util.h"
#include <string.h>   /* TEXKIT_INIT_STRUCT uses memset */

#define N_RUNS 200

int main(void) {
    texkit_std_mem *mem;
    texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
    texkit_config cfg;
    texkit_engine *e;
    const texkit_error *err = NULL;
    int i;

    TEXKIT_INIT_STRUCT(cfg);
    cfg.io = &io;
    /* exercise a non-default limit so the context ctor allocates a real array */
    cfg.limits.main_memory = 300000;

    e = texkit_create(&cfg, &err);
    CHECK(e != NULL);
    CHECK(err == NULL);
    if (!e) { texkit_std_mem_free(mem); return TEST_REPORT("inert"); }

    for (i = 0; i < N_RUNS; ++i) {
        texkit_run_options opt;
        texkit_test_opts(&opt);
        /* JOB_END ships nothing and is rerunnable (an EMPTY run would fatal and
         * make the engine destroy-only). The run must complete OK each time and
         * leave the engine idle and re-runnable -- the sequential-rerun leak
         * harness for ASan. */
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);
    }
    CHECK(texkit_engine_last_error(e) == NULL);

    texkit_destroy(e);
    texkit_std_mem_free(mem);
    return TEST_REPORT("inert");
}
