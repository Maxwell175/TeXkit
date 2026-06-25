#ifndef TEXKIT_STATUS_H
#define TEXKIT_STATUS_H
#include "texkit_abi.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Canonical result code. Underlying width pinned to int32 (sentinel below)
 * so enum size is part of the ABI and never shifts under -fshort-enums or a
 * new large enumerator. Values FROZEN; new codes append within a band only.
 * Bands let a host range-test a family without listing every code:
 *   0 ok | 1..99 non-fatal control | 100..199 usage/ABI | 200..299 IO/seam
 *   | 300..399 engine | 400..499 exhaustion | 900..999 internal.
 * if (status) reads as "if not ok". */
typedef enum texkit_status {
    TEXKIT_OK = 0,

    /* non-fatal CONTROL (1..99): expected outcomes, NOT failures. This band
     * distinguishes \openin's 'absent, fine' (NOT_FOUND) from a required
     * resource's 'absent, error' (TEXKIT_ERR_INPUT). For INPUT presence the
     * AUTHORITATIVE channel is the open-result found/accepted flag (see
     * texkit_io.h); NOT_FOUND-as-status is only for callers that want a hard
     * resolution failure surfaced through status. */
    TEXKIT_NOT_FOUND    = 1,  /* resource absent; caller decides fatality   */
    TEXKIT_END_OF_INPUT = 2,  /* read past end of an input handle           */
    TEXKIT_DENIED       = 3,  /* policy refusal (e.g. \write18, no seam)     */
    TEXKIT_ABORTED      = 4,  /* a host callback requested cancellation      */

    /* caller / usage / ABI-contract (100..199) */
    TEXKIT_ERR_INVALID_ARGUMENT = 100,
    TEXKIT_ERR_INVALID_HANDLE   = 101,
    TEXKIT_ERR_ABI_VERSION      = 102, /* struct_size/version unacceptable  */
    TEXKIT_ERR_UNSUPPORTED      = 103, /* e.g. random access on a non-seekable
                                        * handle for .fmt undump / .tfm     */
    TEXKIT_ERR_INVALID_STATE    = 104, /* wrong lifecycle phase; engine
                                        * destroy-only after a fatal run    */
    TEXKIT_ERR_BUSY             = 105, /* engine already running elsewhere   */

    /* resource & I/O (200..299): the seam families */
    TEXKIT_ERR_IO     = 200,
    TEXKIT_ERR_INPUT  = 201,  /* required input failed (vs benign NOT_FOUND)*/
    TEXKIT_ERR_OUTPUT = 202,
    TEXKIT_ERR_FONT   = 203,  /* found-but-unreadable face (vs NOT_FOUND)   */
    TEXKIT_ERR_SHELL  = 204,  /* shell-escape errored (vs DENIED = policy)  */
    TEXKIT_ERR_FORMAT = 205,  /* .fmt undump failed/incompatible            */
    TEXKIT_ERR_HOST   = 206,  /* a host seam reported its own failure        */

    /* engine / typesetting runtime (300..399) */
    TEXKIT_ERR_ENGINE      = 300,
    TEXKIT_ERR_TEX_FATAL   = 301, /* fatal_error/jump_out; engine destroy-only*/
    TEXKIT_ERR_TEX_SYNTAX  = 302,
    TEXKIT_ERR_INTERRUPTED = 303, /* cooperative cancel via texkit_interrupt */

    /* resource exhaustion (400..499) */
    TEXKIT_ERR_OUT_OF_MEMORY = 400,
    TEXKIT_ERR_CAPACITY      = 401, /* a TeX capacity (mem/pool/save) exceeded*/

    /* internal / unknown (900..999) */
    TEXKIT_ERR_INTERNAL = 900,
    TEXKIT_ERR_UNKNOWN  = 999,

    TEXKIT_STATUS_FORCE_INT32 = 0x7fffffff /* pins underlying type to int32  */
} texkit_status;

/* Family predicates; functions (not macros) so band layout can change
 * without recompiling callers. */
TEXKIT_API int TEXKIT_CALL texkit_status_is_ok(texkit_status s);
TEXKIT_API int TEXKIT_CALL texkit_status_is_control(texkit_status s); /* 1..99 */
TEXKIT_API int TEXKIT_CALL texkit_status_is_error(texkit_status s);   /* >=100 */
/* Stable ASCII identifier, e.g. "TEXKIT_ERR_INPUT". Never NULL. For logs. */
TEXKIT_API const char *TEXKIT_CALL texkit_status_name(texkit_status s);

/* Which boundary a rich error came from; appended-only, frozen values. */
typedef enum texkit_seam {
    TEXKIT_SEAM_NONE = 0, TEXKIT_SEAM_INPUT = 1, TEXKIT_SEAM_OUTPUT = 2,
    TEXKIT_SEAM_LOG = 3, TEXKIT_SEAM_SHELL = 4, TEXKIT_SEAM_FONT = 5,
    TEXKIT_SEAM_DRAW = 6, TEXKIT_SEAM_COMMAND = 7,
    TEXKIT_SEAM_FORCE_INT32 = 0x7fffffff
} texkit_seam;

/* Optional rich detail. OWNERSHIP: produced and owned by the library.
 * From texkit_engine_last_error it is valid until the next call on the same
 * engine (do NOT free it). From a failed texkit_create (no engine yet) it is
 * returned through an out-param and the caller releases it with
 * texkit_error_free. Read-only to the host; struct_size reflects the
 * LIBRARY's build, so a newer host detects an older library's narrower
 * object before touching an appended field. */
typedef struct texkit_error {
    size_t        struct_size;     /* sizeof as the LIBRARY built it          */
    uint32_t      struct_version;  /* library's TEXKIT_VERSION                 */
    texkit_status status;          /* mirrors the returned code               */
    texkit_seam   seam;            /* originating boundary or _NONE            */
    const char   *message;         /* UTF-8, NUL-terminated, never NULL        */
    int64_t       host_code;       /* host's code when status==ERR_HOST, else
                                    * engine sub-code (may be 0)               */
    uint32_t      host_code_domain;/* 0 = engine-internal; host-defined else   */
    texkit_bytes  resource;        /* logical name involved, or {NULL,0}       */
    uint32_t      tex_line;        /* 1-based TeX source line, or 0            */
} texkit_error;

/* Free an error returned by a failed texkit_create (no owning engine). Do NOT
 * call on errors from texkit_engine_last_error. NULL is a no-op. */
TEXKIT_API void TEXKIT_CALL texkit_error_free(const texkit_error *err);

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_STATUS_H */
