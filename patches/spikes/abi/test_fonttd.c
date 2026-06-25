/* test_fonttd.c -- teardown of the per-font NATIVE layout engines.  The plain
 * test_teardown loads only cmr10 (a classic TFM font: no HarfBuzz/FreeType
 * layout engine), so it cannot exercise the per-font residual this change
 * closes.  Here each run loads a real OpenType font by file path (so XeTeX
 * builds a XeTeXLayoutEngine: FT_Face + hb_font + hb_face + shaper) and ships a
 * page; without per-font teardown each create/run/destroy leaks that engine and
 * RSS climbs tens of KiB/run.  With tk_engine_free_arrays' release loop +
 * the deleteLayoutEngine fix, the freed memory is reused and RSS stays flat.
 *
 * Set TK_FONTTD_SKIP=1 in the engine build to A/B against the no-teardown case.
 * Needs a real texmf in the env (xetex.pool) + the OTF path to exist. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static long rss_kib(void) {
    long sz = 0, res = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return -1;
    if (fscanf(f, "%ld %ld", &sz, &res) != 2) res = -1;
    fclose(f);
    return res < 0 ? -1 : res * (long)(sysconf(_SC_PAGESIZE) / 1024);
}

static texkit_bytes B(const char *s) { texkit_bytes b; b.data=(const unsigned char*)s; b.len=strlen(s); return b; }

static int one(const char *doc) {
    texkit_config cfg; texkit_run_options opts; const texkit_error *err = NULL;
    texkit_engine *e; texkit_status st;
    memset(&cfg, 0, sizeof cfg); cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    e = texkit_create(&cfg, &err);
    if (!e) return -1;
    memset(&opts, 0, sizeof opts); opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    opts.input_name = B(doc);
    opts.job_name   = B("fonttd");
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;
    st = texkit_run(e, &opts);
    texkit_destroy(e);
    return (int)st;
}

int main(int argc, char **argv) {
    const char *OTF = "/usr/share/fonts/gsfonts/C059-Roman.otf";
    int n = argc > 1 ? atoi(argv[1]) : 60;
    const char *doc = "/tmp/fonttd/doc.tex";
    long rss1 = 0, rssMid = 0, rssN = 0;
    int i;
    FILE *f;

    if (chdir("/tmp/fonttd") != 0) { if (mkdir("/tmp/fonttd", 0777) || chdir("/tmp/fonttd")) {} }
    if (access(OTF, R_OK) != 0) { fprintf(stderr, "[fonttd] SKIP: %s not found\n", OTF); return 0; }
    f = fopen(doc, "w");
    /* Load the OTF by absolute path ("[...]" = by-file), typeset real glyphs,
       ship a page (no-pdf XDV).  A fresh layout engine is built every run. */
    fprintf(f, "\\catcode`\\{=1 \\catcode`\\}=2 \\catcode`\\#=6\n"
               "\\font\\x=\"[%s]\" at 12pt \\x\n"
               "Native OpenType teardown probe \\char65\\char66\\char67.\\par\n"
               "\\shipout\\hbox{Hello OT}\n\\end\n", OTF);
    fclose(f);

    for (i = 0; i < n; ++i) {
        int r = one(doc);
        if (r != 0) { fprintf(stderr, "[fonttd] run %d failed (status %d)\n", i, r); return 2; }
        if (i == 0)     rss1   = rss_kib();
        if (i == n / 2) rssMid = rss_kib();
    }
    rssN = rss_kib();
    {
        /* The per-run native-font leak (a leaked layout engine = FT_Face +
           hb_font/face + rec + shaper arrays, ~hundreds of KiB) shows up as a
           SUSTAINED linear climb.  Legitimate process-level caches (the
           font-manager singleton, FreeType, the glyph-bbox map) fill in the
           first runs then plateau.  So the steady-state leak is the SECOND-HALF
           slope, not total growth: measure RSS at run n/2 and run n and require
           the tail to be flat.  Without the teardown the tail stays ~960 KiB/run. */
        int half = n - n / 2;
        long tail = rssN - rssMid;
        double tailper = half > 0 ? (double)tail / half : 0.0;
        long budget = 1024 + (long)half * 24;   /* ~24 KiB/run tail allowance */
        fprintf(stderr, "[fonttd] %d native-font create/run/destroy cycles (%s)\n", n, OTF);
        fprintf(stderr, "[fonttd] RSS run1=%ld  mid=%ld  end=%ld KiB ; first-half=%ld tail=%ld KiB (%.1f KiB/run tail)\n",
                rss1, rssMid, rssN, rssMid - rss1, tail, tailper);
        fprintf(stderr, "[fonttd] verdict: %s (tail budget %ld KiB)\n",
                tail <= budget ? "BOUNDED (font teardown works; leak plateaus)" : "LEAKING", budget);
        return tail <= budget ? 0 : 1;
    }
}
