#ifndef TEXKIT_ENGINE_H
#define TEXKIT_ENGINE_H
#include "texkit_abi.h"
#include "texkit_status.h"
#include "texkit_io.h"
#include "texkit_diag.h"
#include "texkit_shell.h"
#include "texkit_font.h"
#include "texkit_draw.h"
#include "texkit_command.h"
#ifdef __cplusplus
extern "C" {
#endif

/* THREAD-SAFETY CONTRACT (normative):
 *  - No internal locking. Distinct engines run fully in parallel on distinct
 *    threads with no shared lock (the payoff of TLS de-globalization).
 *  - A single engine is one-thread-at-a-time: texkit_run swaps the per-thread
 *    Layer-1 context pointer (xetex_tls_ctx = &e->ctx) for the call and
 *    restores it (to its prior value, normally NULL) on EVERY exit path
 *    including the longjmp/fatal path. A concurrent run on the same engine
 *    returns TEXKIT_ERR_BUSY. Per-engine non-reentrancy is also TEXKIT_ERR_BUSY.
 *  - An idle engine may migrate between threads; no affinity beyond a run.
 *  - texkit_abi_version, texkit_status_name and the *_is_* predicates are
 *    pure and callable from any thread anytime.
 * texkit_create/texkit_destroy NEVER touch the TLS pointer; only texkit_run
 * does. This is what delivers reentrancy-across-threads + clean sequential
 * reruns + clean teardown. */

/* Version the LINKED library was built with; compare to compile-time
 * TEXKIT_VERSION at startup. Major mismatch = fatal for the host. */
TEXKIT_API uint32_t      TEXKIT_CALL texkit_abi_version(void);
/* TEXKIT_OK iff the linked library can serve a caller of caller_version
 * (same major, library minor >= caller minor), else TEXKIT_ERR_ABI_VERSION.
 * Pass the compile-time TEXKIT_VERSION. */
TEXKIT_API texkit_status TEXKIT_CALL texkit_abi_check(uint32_t caller_version);

/* Optional allocator seam, size-versioned: NULL table => malloc/free. If a
 * table is supplied, alloc AND free are BOTH required and are used together
 * (a table with alloc but no free is treated as absent => the library uses
 * libc malloc/free for everything, so allocation and release never cross
 * allocators). realloc may be NULL (the library emulates it with
 * alloc+copy+free). userdata is echoed. */
typedef struct texkit_allocator {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;
    TEXKIT_FNPTR(void *, alloc,   (void *userdata, size_t size));
    TEXKIT_FNPTR(void *, realloc, (void *userdata, void *ptr, size_t new_size));
    TEXKIT_FNPTR(void,   free,    (void *userdata, void *ptr));
} texkit_allocator;

/* Owned-array sizes that flow into the Layer-1 xetex_context constructor;
 * 0 => built-in default. (sized from cfg / texmf.cnf.) */
typedef struct texkit_limits {
    size_t main_memory, pool_size, string_vacancies, max_strings;
    size_t buf_size, hash_extra, font_max, font_mem_size;
    size_t save_size, stack_size, param_size, nest_size;
} texkit_limits;

/* Construction config, size-versioned/additive. Build with TEXKIT_INIT_STRUCT
 * then override only what you need; zero-init => every seam inert. The engine
 * COPIES the seam TABLES it needs (config and tables need not outlive the
 * call), but each table's userdata must outlive the engine. Any NULL seam
 * pointer is an inert boundary. */
typedef struct texkit_config {
    size_t   struct_size;
    uint32_t struct_version;

    texkit_limits limits;

    const texkit_io_provider      *io;       /* seams #1,#2 */
    const texkit_log_sink         *log;      /* seam #3 */
    const texkit_shell_hooks      *shell;    /* seam #4 */
    const texkit_font_hooks       *font;     /* seam #5 */
    const texkit_draw_hooks       *draw;     /* seam #6 */
    const texkit_command_registry *commands; /* seam #7 */
    const texkit_allocator        *allocator;/* NULL => malloc/free */

    const char *engine_name;      /* UTF-8, copied; NULL => default */
    size_t      engine_name_len;
    void       *userdata;         /* engine-level cookie; see texkit_engine_userdata */
} texkit_config;

/* Create an engine. Allocate engine -> allocate xetex_context + owned arrays
 * (sized from cfg) -> wire ctx.s_host back to the engine (ONLY engine->host
 * bridge) -> copy seam tables -> undump format if requested. SUCCESS: returns
 * a handle and, if out_err non-NULL, sets *out_err = NULL. FAILURE: returns
 * NULL and, if out_err non-NULL, sets *out_err to a LIBRARY-OWNED error the
 * caller releases with texkit_error_free (no engine exists yet to own it).
 * cfg must be non-NULL with a valid struct_size. Thread-safe; no shared
 * global. */
TEXKIT_API texkit_engine *TEXKIT_CALL
texkit_create(const texkit_config *cfg, const texkit_error **out_err);

/* Tear down: free arrays, close owned handles, free context+engine. NULL is a
 * no-op. Must not race a run on another thread. After a run that returned a
 * fatal status (TEXKIT_ERR_TEX_FATAL) the only valid call is destroy. */
TEXKIT_API void TEXKIT_CALL texkit_destroy(texkit_engine *e);

typedef enum texkit_interaction {
    TEXKIT_INTERACTION_BATCH = 0, TEXKIT_INTERACTION_NONSTOP = 1,
    TEXKIT_INTERACTION_SCROLL = 2, TEXKIT_INTERACTION_ERRORSTOP = 3,
    TEXKIT_INTERACTION_FORCE_INT32 = 0x7fffffff
} texkit_interaction;

/* One run's parameters, size-versioned. All names resolve through the input
 * seam so a sandbox host serves them from memory. format_name {NULL,0} =>
 * virgin (initex) run. */
typedef struct texkit_run_options {
    size_t   struct_size;
    uint32_t struct_version;
    texkit_bytes       format_name;
    texkit_bytes       input_name;
    texkit_bytes       job_name;
    texkit_bytes       first_line;
    texkit_interaction interaction;
} texkit_run_options;

/* Run one job to completion (or fatal error). Synchronous; installs this
 * engine's context as the thread's Layer-1 context for the duration and
 * restores it. TEXKIT_OK on completion; TEXKIT_ABORTED if a draw/command hook
 * cancelled; TEXKIT_ERR_TEX_FATAL on jump_out/fatal_error (engine
 * destroy-only after); TEXKIT_ERR_BUSY on a concurrent same-engine run; rich
 * detail via texkit_engine_last_error. Repeatable on an idle engine for clean
 * sequential reruns. */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_run(texkit_engine *e, const texkit_run_options *opts);

/* Request cooperative cancellation from another thread; the run unwinds at
 * the next checkpoint returning TEXKIT_ERR_INTERRUPTED. No-op if idle. */
TEXKIT_API void TEXKIT_CALL texkit_interrupt(texkit_engine *e);

/* Rich detail for the most recent failed call on THIS engine, or NULL if the
 * last call succeeded. Engine-owned; valid until the next call on the same
 * engine or texkit_destroy. Do NOT pass to texkit_error_free. */
TEXKIT_API const texkit_error *TEXKIT_CALL texkit_engine_last_error(texkit_engine *e);

/* Seam #7 (dynamic). Register a primitive after create but BEFORE the first
 * run; registering during a run returns TEXKIT_ERR_INVALID_STATE. def->fn
 * must be non-NULL. Returns the assigned id via out_id (may be NULL). */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_register_command(texkit_engine *e, const texkit_command_def *def,
                        texkit_command_id *out_id);

/* Engine-level cookie set via config.userdata. Callbacks NEVER receive the
 * engine handle (only their own table's userdata), so seam impls stay
 * decoupled and there is no callback path to xetex_context; this accessor is
 * for host code that holds the handle directly. */
TEXKIT_API void *TEXKIT_CALL texkit_engine_userdata(const texkit_engine *e);

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_ENGINE_H */
