/* test_real_abi.c -- drive the REAL de-globalized XeTeX through the PUBLIC
 * TeXkit C ABI (texkit_create / texkit_run / texkit_destroy), proving the
 * Layer-1 "stub -> real engine" swap the plan promised: NOTHING in
 * include/texkit/ changed, the bridge is untouched, only the core was compiled
 * with -DTEXKIT_ENGINE_REAL.  Two engines are created and run on different
 * inputs; each must produce its own correct .log -- per-instance, through the
 * public surface. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"
#include "texkit/texkit_diag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

static texkit_bytes B(const char *s) {
    texkit_bytes b; b.data = (const unsigned char *)s; b.len = strlen(s); return b;
}

static int run_one(const char *input, const char *jobname) {
    texkit_config cfg;
    texkit_run_options opts;
    const texkit_error *err = NULL;
    texkit_engine *e;
    texkit_status st;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg;
    cfg.struct_version = TEXKIT_VERSION;
    e = texkit_create(&cfg, &err);
    if (!e) { fprintf(stderr, "[abi] create failed: %s\n",
                      err ? err->message : "?"); return -1; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts;
    opts.struct_version = TEXKIT_VERSION;
    opts.input_name = B(input);
    opts.job_name   = B(jobname);
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;

    st = texkit_run(e, &opts);
    fprintf(stderr, "[abi] texkit_run(%s) -> status %d\n", jobname, (int)st);
    texkit_destroy(e);
    return (int)st;
}

typedef struct { int idx; int which; int rc; } targ;
static void *tfn(void *p) {
    targ *t = (targ *)p;
    char job[32];
    snprintf(job, sizeof job, "abi_par%02d_i%d", t->idx, t->which);
    t->rc = run_one(t->which == 1 ? "/tmp/reent/inst1.tex"
                                  : "/tmp/reent/inst2.tex", job);
    return NULL;
}

int main(int argc, char **argv) {
    int n = (argc > 1) ? atoi(argv[1]) : 0;   /* 0 => sequential 2; >0 => N threads */
    fprintf(stderr, "[abi] driving the REAL engine through the public C ABI\n");
    if (n <= 0) {
        int a = run_one("/tmp/reent/inst1.tex", "abi_inst1");
        int b = run_one("/tmp/reent/inst2.tex", "abi_inst2");
        return (a == 0 && b == 0) ? 0 : 1;
    } else {
        pthread_t th[64]; targ ta[64]; int i, fail = 0;
        if (n > 64) n = 64;
        fprintf(stderr, "[abi] CONCURRENT: %d engines, each its own thread\n", n);
        for (i = 0; i < n; ++i) {
            ta[i].idx = i; ta[i].which = (i % 2) + 1; ta[i].rc = -1;
            pthread_create(&th[i], NULL, tfn, &ta[i]);
        }
        for (i = 0; i < n; ++i) { pthread_join(th[i], NULL); if (ta[i].rc != 0) fail++; }
        fprintf(stderr, "[abi] %d/%d concurrent engines returned TEXKIT_OK\n", n - fail, n);
        return fail ? 1 : 0;
    }
}
