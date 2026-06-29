/* texkit_engine.c - Layer-3 lifecycle: create/destroy/run/interrupt, seam
 * table copying with additive versioning, the command registry, and the
 * thread-local context swap that delivers reentrancy + clean teardown.
 *
 * run_job() drives the REAL de-globalized XeTeX engine: it translates the run
 * options into an argv and calls maininit + mainbody, which typeset the job and
 * leave through the per-instance uexit -> longjmp armed in texkit_run (the
 * engine never returns normally). Shipout reaches the host through the draw seam
 * via the texkit-rec hooks. The lifecycle, the thread-local context swap that
 * gives reentrancy + clean teardown, the BUSY/interrupt guards, and the seam
 * plumbing all wrap that engine run. */
#include "texkit_internal.h"
#include "texkit_bridge.h"
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

/* True iff the caller-supplied versioned struct is large enough to contain
 * `field` in full (additive ABI: older callers have a smaller struct_size). */
#define FIELD_PRESENT(p, type, field) \
    ((p)->struct_size >= offsetof(type, field) + sizeof(((type *)0)->field))

/* ---- bootstrap allocation (before the engine, hence before texkit_alloc) -- */

/* Usable only when BOTH alloc and free are present, so boot_alloc and boot_free
 * agree on the engine struct itself (symmetry mirrors texkit_alloc/free). */
static int alloc_table_usable(const texkit_allocator *a) {
    return a && FIELD_PRESENT(a, texkit_allocator, alloc) && a->alloc
             && FIELD_PRESENT(a, texkit_allocator, free)  && a->free;
}
static void *boot_alloc(const texkit_allocator *a, size_t n) {
    if (alloc_table_usable(a)) return a->alloc(a->userdata, n);
    return malloc(n);
}
static void boot_free(const texkit_allocator *a, void *p) {
    if (alloc_table_usable(a)) { a->free(a->userdata, p); return; }
    free(p);
}


/* The de-globalized engine's two entry points (lib/texmfmp.c + generated).
 * maininit parses args + sets up kpathsea/terminal; mainbody runs the job and
 * exits via uexit, which -- with s_library_mode set + s_jump_buf armed by
 * texkit_run -- longjmps back instead of exit()ing. */
extern void maininit(int ac, char **av);
extern void mainbody(void);

/* ---- create-time error (no engine yet to own it) ----
 * Co-allocated struct+message via the C runtime malloc, because the public
 * texkit_error_free uses free(). Returns the const handle the API hands back. */
static const texkit_error *make_create_error(texkit_status status,
                                             texkit_seam seam,
                                             const char *message) {
    texkit_error *err;
    char *msg;
    size_t mlen;
    if (!message) message = texkit_status_name(status);
    mlen = strlen(message);
    err = (texkit_error *)malloc(sizeof(texkit_error) + mlen + 1);
    if (!err) return NULL; /* nothing else we can do; caller sees NULL out_err */
    memset(err, 0, sizeof(*err));
    msg = (char *)(err + 1);
    memcpy(msg, message, mlen + 1);
    err->struct_size    = sizeof(texkit_error);
    err->struct_version = TEXKIT_VERSION;
    err->status         = status;
    err->seam           = seam;
    err->message        = msg;
    return err;
}

/* ---- versioned seam-table copy ----
 * Copy min(caller_size, our_size) bytes of a versioned table into the engine's
 * own full-size copy (trailing bytes stay zero => absent fnptrs => inert), and
 * normalize the stored struct_size to ours. Returns 1 if a (non-NULL) table
 * was present (sets the have-flag), else 0. */
static unsigned char copy_table(void *dst, size_t dst_size, const void *src) {
    memset(dst, 0, dst_size);
    if (!src) return 0;
    {
        size_t src_size = 0;
        size_t n;
        memcpy(&src_size, src, sizeof(size_t)); /* first field is struct_size */
        n = src_size < dst_size ? src_size : dst_size;
        memcpy(dst, src, n);
        memcpy(dst, &dst_size, sizeof(size_t)); /* normalize to our extent */
    }
    return 1;
}

/* ---- command registry (shared by create + texkit_register_command) ---- */

static texkit_status add_command(texkit_engine *e, const texkit_command_def *def,
                                 texkit_command_id *out_id) {
    texkit_command_entry *slot;
    char *namecopy;
    if (!def || !def->fn) return TEXKIT_ERR_INVALID_ARGUMENT;
    if (e->command_count == e->command_cap) {
        size_t newcap = e->command_cap ? e->command_cap * 2 : 8;
        texkit_command_entry *grown = (texkit_command_entry *)
            texkit_realloc(e, e->commands,
                           e->command_cap * sizeof(*grown),   /* old size */
                           newcap * sizeof(*grown));          /* new size */
        if (!grown) return TEXKIT_ERR_OUT_OF_MEMORY;
        e->commands = grown;
        e->command_cap = newcap;
    }
    namecopy = (char *)texkit_alloc(e, def->name_len + 1);
    if (!namecopy) return TEXKIT_ERR_OUT_OF_MEMORY;
    if (def->name && def->name_len) memcpy(namecopy, def->name, def->name_len);
    namecopy[def->name_len] = '\0';

    slot = &e->commands[e->command_count++];
    slot->id       = e->next_command_id++;
    slot->fn       = def->fn;
    slot->userdata = def->userdata;
    slot->name     = namecopy;
    slot->name_len = def->name_len;
    if (out_id) *out_id = slot->id;
    return TEXKIT_OK;
}

/* ====================================================================== */
/* Lifecycle                                                              */
/* ====================================================================== */

texkit_engine *TEXKIT_CALL
texkit_create(const texkit_config *cfg, const texkit_error **out_err) {
    const texkit_allocator *boot = NULL;
    texkit_engine *e;

    if (out_err) *out_err = NULL;

    if (!cfg || cfg->struct_size < offsetof(texkit_config, limits)) {
        if (out_err) *out_err = make_create_error(
            TEXKIT_ERR_INVALID_ARGUMENT, TEXKIT_SEAM_NONE,
            "texkit_create: cfg is NULL or struct_size too small");
        return NULL;
    }
    if (texkit_abi_check(cfg->struct_version) != TEXKIT_OK) {
        if (out_err) *out_err = make_create_error(
            TEXKIT_ERR_ABI_VERSION, TEXKIT_SEAM_NONE,
            "texkit_create: incompatible ABI version");
        return NULL;
    }

    if (FIELD_PRESENT(cfg, texkit_config, allocator) && cfg->allocator)
        boot = cfg->allocator;

    e = (texkit_engine *)boot_alloc(boot, sizeof(*e));
    if (!e) {
        if (out_err) *out_err = make_create_error(
            TEXKIT_ERR_OUT_OF_MEMORY, TEXKIT_SEAM_NONE,
            "texkit_create: engine allocation failed");
        return NULL;
    }
    memset(e, 0, sizeof(*e));
    atomic_init(&e->run_lock, 0);
    atomic_init(&e->interrupt_flag, 0);
    e->state = TEXKIT_ENGINE_IDLE;
    e->next_command_id = 1;

    /* Copy the allocator table FIRST so texkit_alloc works for everything
     * else; then the remaining seam tables. */
    e->have.allocator = copy_table(&e->allocator, sizeof(e->allocator),
                            FIELD_PRESENT(cfg, texkit_config, allocator) ? cfg->allocator : NULL);
    e->have.io    = copy_table(&e->io,    sizeof(e->io),
                            FIELD_PRESENT(cfg, texkit_config, io)    ? cfg->io    : NULL);
    e->have.log   = copy_table(&e->log,   sizeof(e->log),
                            FIELD_PRESENT(cfg, texkit_config, log)   ? cfg->log   : NULL);
    e->have.shell = copy_table(&e->shell, sizeof(e->shell),
                            FIELD_PRESENT(cfg, texkit_config, shell) ? cfg->shell : NULL);
    e->have.font  = copy_table(&e->font,  sizeof(e->font),
                            FIELD_PRESENT(cfg, texkit_config, font)  ? cfg->font  : NULL);
    e->have.draw  = copy_table(&e->draw,  sizeof(e->draw),
                            FIELD_PRESENT(cfg, texkit_config, draw)  ? cfg->draw  : NULL);

    if (FIELD_PRESENT(cfg, texkit_config, userdata))
        e->userdata = cfg->userdata;

    /* Wire the ONLY engine->host bridge before anything can call back. */
    e->ctx.s_host = e;


    /* Seam #7: initial registry copied from cfg. */
    if (FIELD_PRESENT(cfg, texkit_config, commands) && cfg->commands) {
        const texkit_command_registry *reg = cfg->commands;
        if (FIELD_PRESENT(reg, texkit_command_registry, commands) &&
            FIELD_PRESENT(reg, texkit_command_registry, command_count)) {
            size_t i;
            for (i = 0; i < reg->command_count; ++i) {
                if (add_command(e, &reg->commands[i], NULL) != TEXKIT_OK) {
                    if (out_err) *out_err = make_create_error(
                        TEXKIT_ERR_INVALID_ARGUMENT, TEXKIT_SEAM_COMMAND,
                        "texkit_create: invalid command registration");
                    texkit_destroy(e);
                    return NULL;
                }
            }
        }
    }

    return e;
}

void TEXKIT_CALL texkit_destroy(texkit_engine *e) {
    texkit_allocator a;
    int ha;
    if (!e) return;

    /* Free the command registry (names + array). */
    {
        size_t i;
        for (i = 0; i < e->command_count; ++i)
            texkit_free(e, e->commands[i].name);
        texkit_free(e, e->commands);
        e->commands = NULL;
        e->command_count = e->command_cap = 0;
    }

    texkit_clear_error(e);                       /* frees last_error via seam */
    /* Free the engine's self-allocated per-context arrays (the multi-MB memory
     * image).  tk_engine_free_arrays operates on xetex_tls_ctx, so point it at
     * this engine for the call, then restore the caller's TLS context. */
    {
        extern void tk_engine_free_arrays(void);
        extern void tk_text_teardown(void);
        xetex_context *prev = xetex_tls_ctx;
        xetex_tls_ctx = &e->ctx;
        tk_text_teardown();        /* flush/close any host text cookie, free registry */
        tk_engine_free_arrays();
        xetex_tls_ctx = prev;
    }

    /* Snapshot the allocator before freeing the struct it lives in. */
    a = e->allocator;
    ha = e->have.allocator;
    boot_free(ha ? &a : NULL, e);
}

/* ====================================================================== */
/* The job.  Build an argv from the run options and call maininit + mainbody,  */
/* which typeset and then exit via the per-instance uexit->longjmp armed in     */
/* texkit_run.                                                                  */
/* ====================================================================== */


/* A copied texkit_bytes name as a NUL-terminated C string in a caller buffer.
 * Returns the length (excluding NUL); truncates to cap-1.  Shared by both jobs. */
static size_t bytes_to_cstr(texkit_bytes b, char *dst, size_t cap) {
    size_t n = b.len;
    if (cap == 0) return 0;            /* avoid size_t underflow of cap-1 */
    if (n > cap - 1) n = cap - 1;
    if (b.data && n) memcpy(dst, b.data, n);
    dst[n] = '\0';
    return n;
}

/* optind reset between runs. Declared directly rather than via <getopt.h>: the
 * engine headers already pull in kpathsea's getopt.h, and including the system
 * one too redefines `struct option' on macOS. `optind' is the standard POSIX
 * extern int. */
extern int optind;

/* The engine's per-instance state lives in xetex_context, so distinct engines
 * run concurrently -- EXCEPT maininit, which uses libc getopt (process-global
 * optind/optarg, not MT-safe) plus one-time discovery setup.  Serialize just
 * maininit; the heavy per-instance work (mainbody) overlaps freely.  The
 * thread-local "held" flag lets texkit_run release the lock if maininit itself
 * longjmps (a fatal before mainbody).
 *
 * The mutex is portable across toolchains: MSVC has no <pthread.h>, so use C11
 * <threads.h> there (mtx_t has no static initializer, so init once via
 * call_once); GCC/Clang keep the pthread path unchanged. */
#if defined(_MSC_VER)
#  include <threads.h>
static mtx_t      g_maininit_mtx;
static once_flag  g_maininit_once = ONCE_FLAG_INIT;
static void       tk_maininit_mtx_init(void) { mtx_init(&g_maininit_mtx, mtx_plain); }
#  define TK_MAININIT_LOCK()   (call_once(&g_maininit_once, tk_maininit_mtx_init), \
                                (void)mtx_lock(&g_maininit_mtx))
#  define TK_MAININIT_UNLOCK() ((void)mtx_unlock(&g_maininit_mtx))
#else
#  include <pthread.h>
static pthread_mutex_t g_maininit_mtx = PTHREAD_MUTEX_INITIALIZER;
#  define TK_MAININIT_LOCK()   ((void)pthread_mutex_lock(&g_maininit_mtx))
#  define TK_MAININIT_UNLOCK() ((void)pthread_mutex_unlock(&g_maininit_mtx))
#endif
static _Thread_local int g_maininit_held;

/* The real job: translate run options into an argv and drive the engine.
 * maininit+mainbody never return -- the engine exits through uexit, which (with
 * s_library_mode set and s_jump_buf armed by texkit_run) longjmps back there.
 * File I/O still goes through the engine's own kpathsea/stdio for now (routing
 * it through the host io/log seams is the remaining production step). */
static texkit_status run_job(texkit_engine *e, const texkit_run_options *opts) {
    char inbuf[1024], jobbuf[600], jobopt[640], fmtbuf[600], fmtopt[640];
    char *av[12];
    int ac = 0;
    if (atomic_load(&e->interrupt_flag)) return TEXKIT_ERR_INTERRUPTED;
    av[ac++] = (char *)"xetex";
    /* A format name => load that precompiled .fmt (real documents); none => -ini
       (virgin engine, e.g. to \dump a format).  Found via the host input seam
       or kpathsea/TEXFORMATS, same as any other file. e-TeX extensions are
       requested with -etex ONLY when building a format (-ini): they get baked
       into the .fmt, and passing -etex alongside -fmt is rejected by xetex
       ("-etex only works with -ini") and aborts the run after shipout. */
    if (FIELD_PRESENT(opts, texkit_run_options, format_name) && opts->format_name.len) {
        size_t n = bytes_to_cstr(opts->format_name, fmtbuf, sizeof fmtbuf);
        snprintf(fmtopt, sizeof fmtopt, "-fmt=%.*s", (int)n, fmtbuf);
        av[ac++] = fmtopt;
    } else {
        av[ac++] = (char *)"-etex";                  /* LaTeX requires e-TeX; bake it into the format */
        av[ac++] = (char *)"-ini";
    }
    av[ac++] = (char *)"-no-pdf";                    /* emit XDV (host-captured), not pipe to xdvipdfmx */
    av[ac++] = (char *)"-interaction=nonstopmode";
    if (FIELD_PRESENT(opts, texkit_run_options, job_name) && opts->job_name.len) {
        size_t n = bytes_to_cstr(opts->job_name, jobbuf, sizeof jobbuf);
        snprintf(jobopt, sizeof jobopt, "-jobname=%.*s", (int)n, jobbuf);
        av[ac++] = jobopt;
    }
    if (FIELD_PRESENT(opts, texkit_run_options, input_name) && opts->input_name.len) {
        bytes_to_cstr(opts->input_name, inbuf, sizeof inbuf);
        av[ac++] = inbuf;
    }
    av[ac] = NULL;
    TK_MAININIT_LOCK(); g_maininit_held = 1;
    optind = 0;                                      /* fresh getopt parse */
    maininit(ac, av);                                /* serialized (getopt/kpse) */
    g_maininit_held = 0; TK_MAININIT_UNLOCK();
    mainbody();                                      /* concurrent; longjmps via uexit */
    return TEXKIT_OK;                                /* unreachable */
}

texkit_status TEXKIT_CALL
texkit_run(texkit_engine *e, const texkit_run_options *opts) {
    xetex_context * volatile prev;   /* volatile: read after setjmp */
    int expected = 0;
    texkit_status st;

    if (!e) return TEXKIT_ERR_INVALID_HANDLE;
    if (!opts || opts->struct_size < offsetof(texkit_run_options, format_name))
        return texkit_set_error(e, TEXKIT_ERR_INVALID_ARGUMENT, TEXKIT_SEAM_NONE,
                                "texkit_run: opts NULL or struct_size too small");
    if (e->state == TEXKIT_ENGINE_DEAD)
        return texkit_set_error(e, TEXKIT_ERR_INVALID_STATE, TEXKIT_SEAM_NONE,
                                "texkit_run: engine is destroy-only after a fatal run");

    /* BUSY guard: CAS run_lock 0->1. A concurrent/reentrant run loses. */
    if (!atomic_compare_exchange_strong(&e->run_lock, &expected, 1))
        return TEXKIT_ERR_BUSY; /* deliberately not stored in last_error (racy) */

    texkit_clear_error(e);
    atomic_store(&e->interrupt_flag, 0);
    e->state = TEXKIT_ENGINE_RUNNING;

    /* Install this engine's context as THE thread-local context for the run.
     * This is the sole TLS writer; restored on every exit path below. */
    prev = xetex_tls_ctx;
    xetex_tls_ctx = &e->ctx;

    /* The real engine ALWAYS leaves via uexit->longjmp (both normal completion
     * and jump_out), so the setjmp!=0 branch is the normal return path; the
     * engine's final `history' distinguishes spotless/warn/error from fatal. */
    e->ctx.s_library_mode = 1;
    if (setjmp(e->ctx.s_jump_buf) == 0) {
        st = run_job(e, opts);                   /* unreachable return */
    } else {
        /* If the engine longjmp'd while still inside the serialized maininit
         * (a fatal before mainbody), release the lock we were holding. */
        if (g_maininit_held) { g_maininit_held = 0; TK_MAININIT_UNLOCK(); }
        st = (e->ctx.s_history >= 3) ? TEXKIT_ERR_TEX_FATAL : TEXKIT_OK;
    }

    /* Free THIS run's self-allocated memory image. maininit xmallocarray's the
     * whole multi-MB image (yzmem/zeqtb/yhash/string pool/font tables) fresh on
     * EVERY run, so without freeing here each rerun on the same engine leaks it
     * (200 reruns => ~20 GB). The frees are NULL-safe + idempotent, so the
     * texkit_destroy teardown then finds nothing left to do. Done while this
     * engine's context is still installed (before the TLS restore below). */
    {
        extern void tk_engine_free_arrays(void);
        extern void tk_text_teardown(void);
        tk_text_teardown();        /* flush/close the run's host text cookies */
        tk_engine_free_arrays();   /* free the run's memory-image arrays */
    }

    xetex_tls_ctx = prev;                        /* restore unconditionally */

    /* A fatal engine error makes the instance destroy-only; everything else
     * returns it to idle for clean sequential reruns. */
    e->state = (st == TEXKIT_ERR_TEX_FATAL) ? TEXKIT_ENGINE_DEAD
                                            : TEXKIT_ENGINE_IDLE;
    atomic_store(&e->run_lock, 0);

    if (st == TEXKIT_ERR_TEX_FATAL)
        texkit_set_error(e, st, TEXKIT_SEAM_NONE, "fatal TeX error (jump_out)");
    return st;
}

void TEXKIT_CALL texkit_interrupt(texkit_engine *e) {
    if (!e) return;
    atomic_store(&e->interrupt_flag, 1);
}

const texkit_error *TEXKIT_CALL texkit_engine_last_error(texkit_engine *e) {
    return e ? e->last_error : NULL;
}

texkit_status TEXKIT_CALL
texkit_register_command(texkit_engine *e, const texkit_command_def *def,
                        texkit_command_id *out_id) {
    if (out_id) *out_id = TEXKIT_COMMAND_NONE;
    if (!e) return TEXKIT_ERR_INVALID_HANDLE;
    if (!def || !def->fn)
        return texkit_set_error(e, TEXKIT_ERR_INVALID_ARGUMENT, TEXKIT_SEAM_COMMAND,
                                "texkit_register_command: def NULL or fn NULL");
    /* Registering during a run is forbidden (the registry is read by the run
     * without synchronization). */
    if (atomic_load(&e->run_lock) != 0 || e->state == TEXKIT_ENGINE_RUNNING)
        return texkit_set_error(e, TEXKIT_ERR_INVALID_STATE, TEXKIT_SEAM_COMMAND,
                                "texkit_register_command: not allowed during a run");
    texkit_clear_error(e);
    {
        texkit_status st = add_command(e, def, out_id);
        if (st != TEXKIT_OK)
            return texkit_set_error(e, st, TEXKIT_SEAM_COMMAND,
                                    "texkit_register_command failed");
        return st;
    }
}

void *TEXKIT_CALL texkit_engine_userdata(const texkit_engine *e) {
    return e ? e->userdata : NULL;
}
