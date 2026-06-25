/* reent_driver.c -- Phase-2 reentrancy / concurrency spike for de-globalized XeTeX.
 *
 * Proves the property the whole TeXkit project rests on: the de-globalized
 * engine carries ALL its mutable engine state in the per-instance
 * `xetex_context' reached through the thread-local `xetex_tls_ctx', so it can be
 * (a) re-entered after a run and (b) instantiated more than once -- sequentially
 * AND across threads -- with isolated state.  Stock XeTeX can do neither: it
 * runs once, mutating file-scope globals, and exits the process.
 *
 * Mechanism, with NO change to the generated engine:
 *   - The engine's `main' was renamed to `texkit_xetex_main' (-Dmain=...) so
 *     this file owns the process `main'.
 *   - `uexit' (the engine's only process exit, hit on BOTH normal completion and
 *     jump_out) is overridden to longjmp back -- turning the batch program into a
 *     callable function.
 *   - Each run points `xetex_tls_ctx' at a FRESH zeroed context; a zero
 *     `s_readyalready' makes the engine do its full init, independent of prior runs.
 *
 * Layering note (plan Phase 2.3): the *engine* is per-instance, but the shared
 * *driver/discovery* layer is not fully so yet.  `argc'/`argv' are made
 * thread-local (in texmfmp.c); but getopt (`optind'/`optarg') and kpathsea keep
 * process-global state.  So `maininit' (arg parse + kpathsea + terminal setup)
 * is the shared-infrastructure step and is serialized under a mutex; the
 * per-instance `mainbody' is what we overlap across threads.  Modes:
 *     seq  N      -- N sequential reruns, fresh context each (engine re-entry)
 *     par  N      -- N threads; serialize maininit, overlap mainbody
 *     parlock N   -- N threads; serialize the WHOLE run (threads-can-host check)
 */
#include "xetexd.h"        /* xetex_context, xetex_tls_ctx, web2c types */

#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <getopt.h>        /* optind */
#include <pthread.h>

extern int  texkit_xetex_main(int ac, char **av);  /* maininit + mainbody */
extern void maininit(int ac, char **av);
extern void mainbody(void);

/* Fatal exit is now handled inside the engine (xetexextra.c's uexit): when
   s_library_mode is set and s_jump_buf is armed, uexit longjmps back here
   carrying s_exit_code, instead of exit()ing.  This is the production-shaped,
   PER-INSTANCE recovery (mirrors texkit_run's setjmp(e->ctx.s_jump_buf)) --
   the driver no longer overrides uexit itself. */

static pthread_mutex_t g_init_mtx = PTHREAD_MUTEX_INITIALIZER;

/* Build argv for: xetex -ini -interaction=nonstopmode -jobname=<job> <file> */
static int build_argv(char **av, const char *jobopt, const char *file) {
    int n = 0;
    av[n++] = (char *)"xetex";
    av[n++] = (char *)"-ini";
    av[n++] = (char *)"-interaction=nonstopmode";
    av[n++] = (char *)jobopt;
    av[n++] = (char *)file;
    av[n]   = NULL;
    return n;
}

/* lock_mode: 0 = no lock, 1 = lock maininit only, 2 = lock whole run.
   `locked' is volatile: the engine leaves via uexit->longjmp, which skips any
   in-block unlock, so the lock is released after the setjmp landing instead. */
static int run_engine(xetex_context *ctx, int argc, char **argv, int lock_mode) {
    volatile int locked = 0;
    xetex_tls_ctx = ctx;               /* THE per-instance swap (thread-local ptr) */
    ctx->s_library_mode = 1;           /* make the engine's uexit longjmp, not exit */
    if (setjmp(ctx->s_jump_buf) == 0) {  /* per-instance fatal-recovery frame */
        if (lock_mode >= 1) { pthread_mutex_lock(&g_init_mtx); locked = 1; }
        optind = 0;                    /* glibc: fully reset getopt (not MT-safe) */
        maininit(argc, argv);          /* shared infra: getopt, kpathsea, terminal */
        if (lock_mode == 1) { pthread_mutex_unlock(&g_init_mtx); locked = 0; }
        mainbody();                    /* per-instance engine work; never returns */
        return -999;                   /* unreachable: engine always uexit()s */
    }
    if (locked) pthread_mutex_unlock(&g_init_mtx);  /* whole-run lock: release now */
    return ctx->s_exit_code;
}

typedef struct { int idx; int which; int lock_mode; int rc; } job_t;

static const char *job_file(int which) {
    return which == 1 ? "/tmp/reent/inst1.tex" : "/tmp/reent/inst2.tex";
}

static void *thread_fn(void *arg) {
    job_t *j = (job_t *)arg;
    char jobopt[80]; char *av[8]; int ac;
    xetex_context *ctx = (xetex_context *)calloc(1, sizeof *ctx);
    if (!ctx) { j->rc = -2; return NULL; }
    snprintf(jobopt, sizeof jobopt, "-jobname=par%02d_i%d", j->idx, j->which);
    ac = build_argv(av, jobopt, job_file(j->which));
    j->rc = run_engine(ctx, ac, av, j->lock_mode);
    free(ctx);                         /* engine arrays leak (no teardown yet) */
    return NULL;
}

static int do_sequential(int runs) {
    int i, fails = 0;
    fprintf(stderr, "[reent] SEQUENTIAL: %d runs, fresh per-instance context each\n", runs);
    for (i = 0; i < runs; ++i) {
        char jobopt[80]; char *av[8]; int ac, rc, which = (i % 2) + 1;
        xetex_context *ctx = (xetex_context *)calloc(1, sizeof *ctx);
        if (!ctx) return 2;
        snprintf(jobopt, sizeof jobopt, "-jobname=seq%02d_i%d", i, which);
        ac = build_argv(av, jobopt, job_file(which));
        rc = run_engine(ctx, ac, av, 0);
        fprintf(stderr, "[reent]   run %d (instance %d): exit=%d\n", i, which, rc);
        if (rc != 0 && rc != 1) fails++;
        free(ctx);
    }
    return fails;
}

static int do_parallel(int nthreads, int lock_mode) {
    pthread_t th[64]; job_t jobs[64];
    int i, fails = 0;
    if (nthreads > 64) nthreads = 64;
    fprintf(stderr, "[reent] PARALLEL: %d threads, lock_mode=%d (%s)\n", nthreads,
            lock_mode, lock_mode == 2 ? "whole run serialized" :
                       lock_mode == 1 ? "maininit serialized, mainbody concurrent" :
                       "no lock");
    for (i = 0; i < nthreads; ++i) {
        jobs[i].idx = i; jobs[i].which = (i % 2) + 1;
        jobs[i].lock_mode = lock_mode; jobs[i].rc = -1;
        pthread_create(&th[i], NULL, thread_fn, &jobs[i]);
    }
    for (i = 0; i < nthreads; ++i) {
        pthread_join(th[i], NULL);
        fprintf(stderr, "[reent]   thread %d (instance %d): exit=%d\n",
                i, jobs[i].which, jobs[i].rc);
        if (jobs[i].rc != 0 && jobs[i].rc != 1) fails++;
    }
    return fails;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "seq";
    int n = argc > 2 ? atoi(argv[2]) : 6;
    int fails;
    if      (!strcmp(mode, "seq"))       fails = do_sequential(n);
    else if (!strcmp(mode, "par"))       fails = do_parallel(n, 1);
    else if (!strcmp(mode, "parlock"))   fails = do_parallel(n, 2);
    else if (!strcmp(mode, "parnolock")) fails = do_parallel(n, 0); /* NO maininit lock: tests fully lock-free setup */
    else { fprintf(stderr, "usage: %s seq|par|parlock|parnolock N\n", argv[0]); return 2; }
    fprintf(stderr, "[reent] DONE; %d unexpected exits\n", fails);
    return fails ? 1 : 0;
}
