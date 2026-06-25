#ifndef TEXKIT_INTERNAL_H
#define TEXKIT_INTERNAL_H
/* NON-INSTALLED Layer-3 PRIVATE engine definition. The host can only hold a
 * texkit_engine* (forward-declared in texkit_abi.h); the full struct lives
 * here and embeds xetex_context by value. This physical split is what lets
 * Layer 1 regenerate from web2c without an ABI break: xetex_context /
 * xetex_tls_ctx / s_host never appear in a public-header declaration. */
#include "texkit/texkit_engine.h"
/* Layer-1 backend: the real web2c-generated, de-globalized engine context.
 * xetex_context + xetex_tls_ctx come from the engine's own header; nothing in
 * include/texkit/ and no bridge code depends on its shape. */
#include "xetexd.h"            /* real per-instance xetex_context (de-globalized) */
/* C-ONLY private header: it uses C11 atomics for the run/interrupt guards. No
 * C++ TU includes it (the C++ facade uses the public headers exclusively). */
#include <stdatomic.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct texkit_command_entry {
    texkit_command_id id;
    texkit_command_fn fn;
    void             *userdata;
    char             *name;       /* engine-owned copy */
    size_t            name_len;
} texkit_command_entry;

typedef enum texkit_engine_state {
    TEXKIT_ENGINE_IDLE = 0,
    TEXKIT_ENGINE_RUNNING = 1,
    TEXKIT_ENGINE_DEAD = 2   /* post-fatal: destroy-only */
} texkit_engine_state;

struct texkit_engine {
    xetex_context ctx;            /* owned BY VALUE; ctx.s_host == this engine */

    texkit_engine_state state;

    /* Seam tables COPIED at create (config need not outlive the call). */
    texkit_io_provider io;
    texkit_log_sink    log;
    texkit_shell_hooks shell;
    texkit_font_hooks  font;
    texkit_draw_hooks  draw;
    texkit_allocator   allocator;

    /* have-flags: a partially-filled table is distinguishable from absent.
     * Plain unsigned char (not :1 bitfields) so a 0/1 store is conversion-clean
     * under -Wconversion; the size cost is trivial. */
    struct { unsigned char io, log, shell, font, draw, allocator; } have;

    texkit_command_entry *commands;
    size_t                command_count;
    size_t                command_cap;
    texkit_command_id     next_command_id;

    texkit_error *last_error;     /* engine-owned; texkit_engine_last_error */
    void         *userdata;       /* config.userdata */

    /* Cross-thread guards (the payoff of TLS de-globalization is that these
     * are the ONLY synchronization, and they are per-engine, never global):
     *  - run_lock: CAS 0->1 on run entry; a concurrent/reentrant run loses the
     *    CAS and gets TEXKIT_ERR_BUSY. Distinct engines never touch the same
     *    run_lock, so they stay fully lock-free.
     *  - interrupt_flag: set by texkit_interrupt from another thread; the run
     *    polls it at checkpoints and unwinds with TEXKIT_ERR_INTERRUPTED. */
    atomic_int run_lock;
    atomic_int interrupt_flag;

    /* The current semantic tag-in-force, set by the command API. (It is parked
     * on the engine until a dedicated field is added to the engine context.) */
    uint32_t cur_tag, cur_tag_id;
};

/* Where the in-handler command API stores the current semantic tag. */
#  define TEXKIT_CUR_TAG(e)    ((e)->cur_tag)
#  define TEXKIT_CUR_TAG_ID(e) ((e)->cur_tag_id)

/* The ENTIRE engine->host bridge: recover the Layer-3 engine from the Layer-1
 * context via the per-instance s_host field. No globals. Every bridge fn
 * starts here. */
static inline texkit_engine *texkit_engine_of(xetex_context *ctx) {
    return ctx ? (texkit_engine *)ctx->s_host : NULL;
}

/* Concrete definition of the opaque per-invocation command context (public
 * surface is forward-declared in texkit_command.h). Valid only for the
 * duration of one handler call; the bridge stack-allocates it, points it at
 * the live engine, and the in-handler API (texkit_cmd_*) operates through it.
 * scan_int/emit_marker reach into main_control's live scanner and node list. */
struct texkit_cmd_context {
    texkit_engine *engine;   /* owning engine (==texkit_engine_of(&engine->ctx)) */
};

/* Internal allocation helpers: route through the engine's allocator seam when
 * present, else malloc/free. Defined in texkit_alloc.c. Used for every owned
 * heap block (engine struct excepted - it bootstraps from cfg's allocator). */
void *texkit_alloc(texkit_engine *e, size_t n);
/* old_size is the current size of p (needed to copy-shrink safely when the
 * allocator seam has no native realloc); ignored on the libc path. */
void *texkit_realloc(texkit_engine *e, void *p, size_t old_size, size_t new_size);
void  texkit_free(texkit_engine *e, void *p);

/* Set the engine's rich last_error (engine-owned, freed/replaced each call).
 * Copies message. Returns status verbatim for "return texkit_set_error(...)". */
texkit_status texkit_set_error(texkit_engine *e, texkit_status status,
                               texkit_seam seam, const char *message);
/* Clear last_error at the start of a fallible public call. */
void texkit_clear_error(texkit_engine *e);

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_INTERNAL_H */
