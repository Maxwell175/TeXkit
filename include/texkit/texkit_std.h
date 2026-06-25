#ifndef TEXKIT_STD_H
#define TEXKIT_STD_H
/* texkit-std - Layer 4: OPT-IN default implementations of the boundary seams.
 *
 * This is where all *policy* and all heavyweight *opinion* live, quarantined
 * out of the dependency-free core. A host opts in by linking texkit-std and
 * installing the tables it wants; the core never references any of this. Each
 * factory returns a seam table you place into a texkit_config field.
 *
 * The stateless factories (log/shell/font) return tables with no owned state.
 * The stateful providers (mem/posix) return an opaque object you create, query
 * the table from, and free AFTER the engine using it is destroyed (the table's
 * userdata points into the object). */
#include "texkit/texkit_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Stateless seam tables ----------------------------------------------- */

/* Structured diagnostics -> stdio: severity >= WARNING to stderr, else stdout;
 * prompt() auto-continues (no tty). userdata unused. */
TEXKIT_API texkit_log_sink TEXKIT_CALL texkit_std_log_stdio(void);

/* Shell-escape via the C runtime: AUTHORIZES every request and runs it through
 * system() (write18) / popen() (pipe-in). This is the deliberately dangerous
 * opt-in "I really want real shell-escape" component; a sandbox host must NOT
 * install it (leaving the seam null denies shell-escape). */
TEXKIT_API texkit_shell_hooks TEXKIT_CALL texkit_std_shell_system(void);

/* Font discovery placeholder: always NOT_FOUND. Marks where a real platform
 * resolver (fontconfig / Core Text / DirectWrite) plugs in; shipping it means
 * "no system-font discovery" without leaving the seam null-by-omission. */
TEXKIT_API texkit_font_hooks TEXKIT_CALL texkit_std_font_null(void);

/* ---- In-memory file provider (zero filesystem) --------------------------- */
/* Resolves inputs from a registered set and CAPTURES outputs in memory. Ideal
 * for sandboxes, editors backed by buffers, and the test suite. */
typedef struct texkit_std_mem texkit_std_mem;

TEXKIT_API texkit_std_mem *TEXKIT_CALL texkit_std_mem_new(void);
TEXKIT_API void            TEXKIT_CALL texkit_std_mem_free(texkit_std_mem *m);

/* Register an input resource (name+kind). `data` is COPIED. Returns 0 on
 * success, non-zero on allocation failure. A later add with the same
 * (name,kind) replaces the earlier one. */
TEXKIT_API int TEXKIT_CALL
texkit_std_mem_add_input(texkit_std_mem *m, const char *name, texkit_kind kind,
                         const void *data, size_t len);

/* The provider table; userdata is `m`. Inputs resolve from the registered set
 * (found=0 when absent); every output is accepted and captured. */
TEXKIT_API texkit_io_provider TEXKIT_CALL texkit_std_mem_provider(texkit_std_mem *m);

/* Retrieve a captured output stream by name. Returns the bytes (owned by `m`,
 * valid until texkit_std_mem_free) and sets *out_len; returns NULL if no such
 * output was written. */
TEXKIT_API const void *TEXKIT_CALL
texkit_std_mem_output(texkit_std_mem *m, const char *name, size_t *out_len);

/* ---- POSIX/stdio disk file provider -------------------------------------- */
/* The conventional disk-backed resolver. NOTE: this is intentionally a thin
 * stdio resolver, NOT kpathsea - it does no texmf search-path logic. A full
 * kpathsea-backed resolver (and its quarantined global state) is a separate
 * component; this one resolves `root/name` directly. */
typedef struct texkit_std_posix texkit_std_posix;

/* `root` is prepended to logical names (NULL or "" => current directory). */
TEXKIT_API texkit_std_posix *TEXKIT_CALL texkit_std_posix_new(const char *root);
TEXKIT_API void              TEXKIT_CALL texkit_std_posix_free(texkit_std_posix *p);
TEXKIT_API texkit_io_provider TEXKIT_CALL texkit_std_posix_provider(texkit_std_posix *p);

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_STD_H */
