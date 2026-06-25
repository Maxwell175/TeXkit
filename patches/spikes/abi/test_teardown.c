/* test_teardown.c -- verify per-instance teardown bounds memory.  Run N
 * create/run/destroy cycles in ONE process and watch resident memory (RSS).
 * Without teardown each run leaks its multi-MB array image and RSS climbs
 * ~linearly; with texkit_destroy freeing the arrays, the freed memory is reused
 * by the next run and RSS plateaus after the first.  A long-lived host (a server
 * typesetting many jobs) depends on this. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static texkit_bytes B(const char *s) {
    texkit_bytes b; b.data = (const unsigned char *)s; b.len = strlen(s); return b;
}

/* Resident set size in KiB, from /proc/self/statm (field 2 = resident pages). */
static long rss_kib(void) {
    long sz = 0, res = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return -1;
    if (fscanf(f, "%ld %ld", &sz, &res) != 2) res = -1;
    fclose(f);
    return res < 0 ? -1 : res * (long)(sysconf(_SC_PAGESIZE) / 1024);
}

static int one(void) {
    texkit_config cfg; texkit_run_options opts; const texkit_error *err = NULL;
    texkit_engine *e; texkit_status st;
    memset(&cfg, 0, sizeof cfg); cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    e = texkit_create(&cfg, &err);
    if (!e) return -1;
    memset(&opts, 0, sizeof opts); opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    opts.input_name = B("/tmp/reent/inst1.tex");
    opts.job_name   = B("tdjob");
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;
    st = texkit_run(e, &opts);
    texkit_destroy(e);
    return (int)st;
}

int main(int argc, char **argv) {
    int n = argc > 1 ? atoi(argv[1]) : 40;
    long rss_after_first = 0, rss_end = 0;
    int i;
    for (i = 0; i < n; ++i) {
        if (one() != 0) { fprintf(stderr, "[td] run %d failed\n", i); return 2; }
        if (i == 0) rss_after_first = rss_kib();
    }
    rss_end = rss_kib();
    fprintf(stderr, "[td] %d create/run/destroy cycles\n", n);
    fprintf(stderr, "[td] RSS after run 1: %ld KiB ; after run %d: %ld KiB ; growth: %ld KiB\n",
            rss_after_first, n, rss_end, rss_end - rss_after_first);
    /* Pass if growth over (n-1) runs is small (a per-run ~4 MB leak would be
       tens of MB over 40 runs).  Allow a modest cushion for heap fragmentation. */
    {
        long growth = rss_end - rss_after_first;
        /* A per-run leak of the array image is ~4 MB/run.  Allow 256 KiB/run for
           the bounded residual (per-font/ICU + kpathsea caches + fragmentation);
           that is 16x below even a 1/10th-image leak, so it cleanly separates
           "bounded" from "leaking". */
        long budget = 2048 + (long)n * 256;
        fprintf(stderr, "[td] verdict: %s (growth %ld KiB, budget %ld KiB, %.1f KiB/run)\n",
                growth <= budget ? "BOUNDED (teardown works)" : "LEAKING",
                growth, budget, n > 1 ? (double)growth / (n - 1) : 0.0);
        return growth <= budget ? 0 : 1;
    }
}
