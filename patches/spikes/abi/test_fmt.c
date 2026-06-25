/* test_fmt.c -- real precompiled-format loading through the public TeXkit ABI.
 *
 * Run 1: texkit_run with NO format (the -ini path) on the stock bug73.tex, which
 *        \input's basic.tex and \dump's a format -> writes tkfmt.fmt.
 * Run 2: texkit_run WITH format_name="tkfmt" on a doc that uses a macro the
 *        format defined (\fmtname) -- proving the format's state (macros +
 *        catcodes) was undumped into the fresh engine instance.
 *
 * This exercises Phase 2.2 (dump/undump consistency) against the de-globalized,
 * per-instance engine, driven entirely through texkit_create/run/destroy. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"

#include <stdio.h>
#include <string.h>

#define BUG73 "/mnt/Data2/TeXkit/third_party/texlive-source/texk/web2c/xetexdir/tests/bug73.tex"

static texkit_bytes B(const char *s) {
    texkit_bytes b; b.data = (const unsigned char *)s; b.len = s ? strlen(s) : 0; return b;
}

static int run(const char *fmt, const char *input, const char *job) {
    texkit_config cfg;
    texkit_run_options opts;
    const texkit_error *err = NULL;
    texkit_engine *e;
    texkit_status st;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    e = texkit_create(&cfg, &err);
    if (!e) { fprintf(stderr, "create failed\n"); return -1; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    if (fmt) opts.format_name = B(fmt);
    opts.input_name = B(input);
    opts.job_name   = B(job);
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;

    st = texkit_run(e, &opts);
    fprintf(stderr, "[fmt] texkit_run(fmt=%s, job=%s) -> status %d\n",
            fmt ? fmt : "(none/-ini)", job, (int)st);
    texkit_destroy(e);
    return (int)st;
}

int main(void) {
    int a, b;
    FILE *f = fopen("/tmp/reent/usefmt.tex", "w");
    if (!f) { perror("usefmt.tex"); return 2; }
    /* If the format loaded, \fmtname is "basic" and {,} are begin/end-group. */
    fputs("\\message{TKFMT-LOADED fmtname=[\\fmtname]}\n\\end\n", f);
    fclose(f);

    fprintf(stderr, "[fmt] building a format from bug73.tex (-ini + \\dump)...\n");
    a = run(NULL, BUG73, "tkfmt");                 /* -> tkfmt.fmt */
    fprintf(stderr, "[fmt] loading tkfmt.fmt and running a doc that uses it...\n");
    b = run("tkfmt", "/tmp/reent/usefmt.tex", "usejob");
    return (a == 0 && b == 0) ? 0 : 1;
}
