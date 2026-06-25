#ifndef TEXKIT_DIAG_H
#define TEXKIT_DIAG_H
#include "texkit_abi.h"
#include "texkit_status.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Severity ladder, assigned at the bridge from the call site (print_err ->
 * ERROR, overfull report -> WARNING). int32-pinned. */
typedef enum texkit_severity {
    TEXKIT_SEV_TRACE = 0,   /* \tracing* output, \show, diagnostic dumps. */
    TEXKIT_SEV_INFO = 1,    /* banner, file echoes, stats. */
    TEXKIT_SEV_WARNING = 2, /* overfull/underfull boxes, undefined refs. */
    TEXKIT_SEV_ERROR = 3,   /* recoverable TeX error (print_err). */
    TEXKIT_SEV_FATAL = 4,   /* fatal_error / capacity exceeded; run aborts. */
    TEXKIT_SEV_FORCE_INT32 = 0x7fffffff
} texkit_severity;

/* Category - ORTHOGONAL to severity (an overfull box is WARNING+TYPESET).
 * Lets a host route/filter without string matching. int32-pinned. */
typedef enum texkit_diag_category {
    TEXKIT_CAT_GENERAL = 0, TEXKIT_CAT_FILE = 1, TEXKIT_CAT_FONT = 2,
    TEXKIT_CAT_TYPESET = 3, TEXKIT_CAT_MACRO = 4, TEXKIT_CAT_REF = 5,
    TEXKIT_CAT_PAGE = 6, TEXKIT_CAT_CAPACITY = 7, TEXKIT_CAT_STATS = 8,
    TEXKIT_CAT_FORCE_INT32 = 0x7fffffff
} texkit_diag_category;

/* Source locus - WHERE the engine currently is, filled from the engine input
 * stack (the same data TeX uses for its "l.NNN ..." context lines). The
 * editor needs COLUMN for precise marker placement. Best-effort: line/column
 * == 0 means unknown. name is the logical input name (matching what the
 * input seam resolved), BORROWED for the callback. */
typedef struct texkit_source_locus {
    const char *name;   /* logical input name, or NULL. Borrowed; copy to keep.*/
    size_t      name_len;
    int32_t     line;   /* 1-based line, or 0 if unknown. */
    int32_t     column; /* 1-based column, or 0 if unknown. */
} texkit_source_locus;

/* One diagnostic event. message is length-counted UTF-8 (TeX prints some
 * control bytes) and BORROWED. locus may be NULL. tex_help carries TeX's
 * multi-line help paragraphs (the explanatory text after an error) as a
 * borrowed array of UTF-8 lines - exactly what a scraper cannot associate. */
typedef struct texkit_diag {
    texkit_severity            severity;
    texkit_diag_category       category;
    const char                *message;     /* borrowed UTF-8, length-counted.*/
    size_t                     message_len;
    const texkit_source_locus *locus;       /* borrowed, or NULL. */
    const char *const         *tex_help;    /* borrowed array, or NULL. */
    size_t                     tex_help_count;
} texkit_diag;

/* How the engine proceeds past an ERROR, reproducing TeX interaction modes
 * without a tty. int32-pinned. */
typedef enum texkit_error_action {
    TEXKIT_ERR_ACTION_CONTINUE = 0, /* recover and keep going (default).      */
    TEXKIT_ERR_ACTION_PROCEED = 1,  /* keep going, stop prompting (scroll).   */
    TEXKIT_ERR_ACTION_QUIT = 2,     /* abort the run.                          */
    TEXKIT_ERR_ACTION_FORCE_INT32 = 0x7fffffff
} texkit_error_action;

/* Terminal/log seam, size-versioned. The host MUST NOT call back into the
 * engine from emit (it runs mid-print with the print machinery on the
 * stack). emit returns void: a diagnostics sink can never fail the run.
 * NULL emit => narration discarded (run completes silently); NULL prompt =>
 * errors auto-CONTINUE (no blocking, no tty); NULL table => both. */
typedef struct texkit_log_sink {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;

    TEXKIT_FNPTR(void, emit, (void *userdata, const texkit_diag *event));
    TEXKIT_FNPTR(texkit_error_action, prompt,
                 (void *userdata, const texkit_diag *event));
} texkit_log_sink;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_DIAG_H */
