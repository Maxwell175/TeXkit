/* test_reentrancy.c - concurrency:
 *   (a) M engines run simultaneously across M threads to completion with NO
 *       shared lock (the payoff of TLS de-globalization);
 *   (b) a single engine is one-thread-at-a-time: a reentrant texkit_run from
 *       inside a draw callback is rejected with TEXKIT_ERR_BUSY, proving the
 *       per-engine run_lock guards the thread-local context swap.
 * Run under the TEXKIT_ASAN / TEXKIT_TSAN build to assert no data races. */
#include "texkit/texkit_engine.h"
#include "test_util.h"
#include <string.h>
#include <pthread.h>

/* ---- (a) many engines, many threads ---- */
/* Each engine instance is HEAVYWEIGHT: it owns a full TeX state (its own
 * self-sized arrays + all tables). Simultaneous lock-free multi-engine execution
 * is the property under test; the counts are kept modest so the PEAK footprint
 * stays bounded. 4 engines x 5 runs proves genuinely concurrent, lock-free,
 * race-free execution -- it runs in <1s at well under 1 GB (texkit_run frees each
 * run's memory image, so reruns do not accumulate). */
#define N_THREADS 4
#define N_RUNS_PER_THREAD 5

static void *worker(void *arg) {
    long *result = (long *)arg;
    texkit_std_mem *mem;                 /* per-thread: the helper makes one per call */
    texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
    texkit_config cfg;
    texkit_engine *e;
    int i;
    long ok = 1;

    TEXKIT_INIT_STRUCT(cfg);
    cfg.io = &io;                        /* cfg.limits is ignored by the real engine */
    e = texkit_create(&cfg, NULL);
    if (!e) { texkit_std_mem_free(mem); *result = 0; return NULL; }

    for (i = 0; i < N_RUNS_PER_THREAD; ++i) {
        texkit_run_options opt;
        texkit_test_opts(&opt);
        if (texkit_run(e, &opt) != TEXKIT_OK) { ok = 0; break; }
    }
    texkit_destroy(e);
    texkit_std_mem_free(mem);
    *result = ok;
    return NULL;
}

/* ---- (b) reentrant run inside a draw callback => BUSY ---- */
static texkit_engine *g_self = NULL;
static texkit_status g_reentrant_status = TEXKIT_OK;
static int g_reentrant_seen = 0;

static texkit_draw_flow TEXKIT_CALL reentrant_emit(void *userdata, const texkit_draw_node *n) {
    texkit_run_options opt;
    (void)userdata; (void)n;
    /* We are mid-run on g_self; calling run again on the SAME engine must lose
     * the run_lock CAS and return BUSY rather than corrupt the TLS swap. The
     * inner call is rejected at the lock before touching any seam, so virgin
     * options are fine. */
    TEXKIT_INIT_STRUCT(opt);
    g_reentrant_status = texkit_run(g_self, &opt);
    g_reentrant_seen = 1;
    return TEXKIT_DRAW_CONTINUE;
}

int main(void) {
    pthread_t threads[N_THREADS];
    long results[N_THREADS];
    int i;

    /* (a) */
    for (i = 0; i < N_THREADS; ++i) {
        results[i] = -1;
        CHECK_EQ_INT(pthread_create(&threads[i], NULL, worker, &results[i]), 0);
    }
    for (i = 0; i < N_THREADS; ++i) {
        pthread_join(threads[i], NULL);
        CHECK_EQ_INT(results[i], 1);
    }

    /* (b) */
    {
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_PAGE);
        texkit_config cfg;
        texkit_draw_hooks draw;
        texkit_run_options opt;
        texkit_engine *e;

        TEXKIT_INIT_STRUCT(cfg);
        cfg.io = &io;                       /* JOB_PAGE ships a rule node => emit fires */
        TEXKIT_INIT_STRUCT(draw);
        draw.emit_node = reentrant_emit;
        cfg.draw = &draw;

        e = texkit_create(&cfg, NULL);
        CHECK(e != NULL);
        g_self = e;

        texkit_test_opts(&opt);
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);  /* outer run completes */
        CHECK(g_reentrant_seen == 1);                  /* callback fired */
        CHECK_EQ_INT(g_reentrant_status, TEXKIT_ERR_BUSY); /* inner run rejected */

        /* engine returned to idle and is re-runnable after the rejected reentry */
        g_reentrant_seen = 0;
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);
        CHECK(g_reentrant_seen == 1);

        texkit_destroy(e);
        texkit_std_mem_free(mem);
    }

    return TEST_REPORT("reentrancy");
}
