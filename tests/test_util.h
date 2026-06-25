#ifndef TEXKIT_TEST_UTIL_H
#define TEXKIT_TEST_UTIL_H
/* Tiny header-only check framework. Each test is one TU with its own main();
 * the static counters get internal linkage per TU, which is exactly right. */
#include <stdio.h>
#include <string.h>
#include "texkit/texkit_engine.h"
#include "texkit/texkit_std.h"

/* Minimal SELF-CONTAINED valid jobs for the real engine (run with -ini, no
 * format). JOB_END ships nothing and returns OK + is rerunnable; JOB_PAGE ships
 * one page carrying a rule node (exercises the draw seam). Used wherever a test
 * needs a successful, repeatable run on the de-globalized XeTeX engine. */
#define TEXKIT_TEST_JOB_END  "\\end\n"
#define TEXKIT_TEST_JOB_PAGE "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n"

/* Build an in-memory io provider serving `src` as the input "j.tex" (output is
 * accepted+discarded by the std mem provider). Free *mem with texkit_std_mem_free
 * after the run. static inline => no unused-function warning in TUs that skip it. */
static inline texkit_io_provider texkit_test_io(texkit_std_mem **mem, const char *src) {
    *mem = texkit_std_mem_new();
    texkit_std_mem_add_input(*mem, "j.tex", TEXKIT_KIND_TEX, src, strlen(src));
    return texkit_std_mem_provider(*mem);
}

/* Fill run options to typeset "j.tex" via -ini in nonstop mode. */
static inline void texkit_test_opts(texkit_run_options *o) {
    TEXKIT_INIT_STRUCT(*o);
    o->input_name.data = (const unsigned char *)"j.tex"; o->input_name.len = 5;
    o->job_name.data   = (const unsigned char *)"j";     o->job_name.len   = 1;
    o->interaction     = TEXKIT_INTERACTION_NONSTOP;
}

static int texkit_test_failures = 0;
static int texkit_test_count = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++texkit_test_count;                                                 \
        if (!(cond)) {                                                       \
            ++texkit_test_failures;                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                    \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                   \
    do {                                                                     \
        long long _va = (long long)(a), _vb = (long long)(b);                \
        ++texkit_test_count;                                                 \
        if (_va != _vb) {                                                    \
            ++texkit_test_failures;                                          \
            fprintf(stderr, "FAIL %s:%d: %s (%lld) != %s (%lld)\n",          \
                    __FILE__, __LINE__, #a, _va, #b, _vb);                   \
        }                                                                    \
    } while (0)

#define TEST_REPORT(name)                                                    \
    (fprintf(stderr, "[%s] %s: %d/%d checks passed\n", (name),               \
             texkit_test_failures ? "FAILURES" : "OK",                       \
             texkit_test_count - texkit_test_failures, texkit_test_count),   \
     texkit_test_failures ? 1 : 0)

#endif /* TEXKIT_TEST_UTIL_H */
