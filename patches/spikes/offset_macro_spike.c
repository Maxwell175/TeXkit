/* Phase 1.3 micro-spike — the load-bearing CPP composition trick.
 *
 * web2c de-globalization (Phase 1.2/1.3) turns each global into a context-struct
 * field reached through a thread-local pointer:
 *      EXTERN memoryword *zmem;          ==>   memoryword *s_zmem;  (in xetex_context)
 *                                              #define zmem (xetex_tls_ctx->s_zmem)
 *
 * The QUESTION this spike answers: web2c already ships offset/accessor macros
 * layered on top of the base arrays, e.g.
 *      #define mem      (zmem - memmin)      (the z-offset trick)
 *      #define link(p)  mem[p].hh.v.RH
 *      #define info(p)  mem[p].hh.v.LH
 * Do those UNCHANGED macros still work once `zmem`/`memmin` themselves become
 * macros over the TLS pointer? They must compose for free via CPP rescan:
 *      mem  ->  (zmem - memmin)  ->  ((ctx->s_zmem) - (ctx->s_memmin))
 * This file proves it, both by checking the preprocessor expansion and by
 * running it (incl. two threads with independent contexts => reentrancy).
 *
 * Build:  cc -std=c11 -Wall -Wextra -Werror offset_macro_spike.c -o spike -lpthread
 * Expand: cc -std=c11 -E offset_macro_spike.c | grep ' = ' */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <assert.h>

typedef int integer;
typedef unsigned short quarterword;
typedef int halfword;

/* A faithfully-shaped slice of web2c's memoryword union (xetexd.h style). */
typedef struct { quarterword b0, b1; halfword rh; } two_halves_hh;
typedef struct { halfword lh, rh; } two_halves_v;
typedef union { struct { halfword LH, RH; } v; struct { quarterword B0, B1; } b; } two_halves;
typedef union {
    integer       i;
    two_halves    hh;
} memoryword;

/* === Phase 1.2: the context struct (one s_-prefixed field per former global) === */
typedef struct xetex_context {
    memoryword *s_zmem;     /* was: EXTERN memoryword *zmem;   (runtime-malloc'd) */
    integer     s_memmin;   /* was: EXTERN integer memmin;                        */
    void       *s_host;     /* the generic escape-hatch global added via .ch      */
} xetex_context;

/* === Phase 1.3: the TLS pointer + the per-global accessor macros === */
_Thread_local xetex_context *xetex_tls_ctx;
#define zmem   (xetex_tls_ctx->s_zmem)
#define memmin (xetex_tls_ctx->s_memmin)

/* === existing web2c macros, COPIED VERBATIM (these are NOT changed by the patch) === */
#define mem     (zmem - memmin)          /* the z-offset trick */
#define link(p) mem[(p)].hh.v.RH
#define info(p) mem[(p)].hh.v.LH

/* A line marked so `cc -E ... | grep` shows the fully-composed expansion. */
static void marker_for_expansion(int p) {
    link(p) = info(p);   /* expansion = ((xetex_tls_ctx->s_zmem) - (xetex_tls_ctx->s_memmin))[(p)]... */
}

static xetex_context *make_ctx(int n) {
    xetex_context *c = (xetex_context *)calloc(1, sizeof(*c));
    c->s_zmem = (memoryword *)calloc((size_t)n, sizeof(memoryword));
    c->s_memmin = 0;            /* memmin commonly 0; nonzero exercises the offset */
    c->s_host = c;
    return c;
}
static void free_ctx(xetex_context *c) { free(c->s_zmem); free(c); }

static void exercise(xetex_context *c, halfword base) {
    xetex_tls_ctx = c;
    /* write through the composed macros */
    link(10) = base + 1;
    info(10) = base + 2;
    mem[11].i = base + 3;
    /* read back through the same macros */
    assert(link(10) == base + 1);
    assert(info(10) == base + 2);
    assert(mem[11].i == base + 3);
    /* and the raw struct field agrees (proves the macro really hit s_zmem) */
    assert(c->s_zmem[10].hh.v.RH == base + 1);
    assert(c->s_zmem[10].hh.v.LH == base + 2);
}

typedef struct { xetex_context *c; halfword base; } targ;
static void *thread_main(void *p) {
    targ *t = (targ *)p;
    int i;
    for (i = 0; i < 100000; ++i) exercise(t->c, t->base);  /* hammer for races */
    return NULL;
}

int main(void) {
    /* (1) nonzero memmin: prove the offset composes correctly */
    {
        xetex_context *c = make_ctx(64);
        c->s_memmin = 8;                 /* mem = zmem - 8, so mem[10] == zmem[2] */
        xetex_tls_ctx = c;
        mem[10].i = 1234;
        assert(c->s_zmem[2].i == 1234);  /* offset applied through the TLS pointer */
        (void)marker_for_expansion;
        free_ctx(c);
        printf("ok: nonzero-memmin offset composes through the TLS pointer\n");
    }

    /* (2) two threads, independent contexts, no shared global => reentrant */
    {
        xetex_context *a = make_ctx(64), *b = make_ctx(64);
        targ ta = { a, 1000 }, tb = { b, 5000 };
        pthread_t t1, t2;
        pthread_create(&t1, NULL, thread_main, &ta);
        pthread_create(&t2, NULL, thread_main, &tb);
        pthread_join(t1, NULL);
        pthread_join(t2, NULL);
        /* each thread saw only its own context's array */
        assert(a->s_zmem[10].hh.v.RH == 1001);
        assert(b->s_zmem[10].hh.v.RH == 5001);
        free_ctx(a); free_ctx(b);
        printf("ok: two engines, two threads, composed macros, no interference\n");
    }

    printf("PASS: offset/accessor macros compose over the TLS-pointer base\n");
    return 0;
}
