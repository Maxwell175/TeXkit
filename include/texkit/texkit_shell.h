#ifndef TEXKIT_SHELL_H
#define TEXKIT_SHELL_H
#include "texkit_abi.h"
#include "texkit_status.h"
#include "texkit_io.h"   /* texkit_input_handle + texkit_input_vtable */
#ifdef __cplusplus
extern "C" {
#endif

/* The route TeX reached the shell through, so the host can apply different
 * policy to each. int32-pinned. */
typedef enum texkit_shell_kind {
    TEXKIT_SHELL_WRITE18 = 0, /* \write18{cmd} / \immediate\write18 */
    TEXKIT_SHELL_PIPE_IN = 1, /* \input "|cmd" / \openin on a pipe   */
    TEXKIT_SHELL_FORCE_INT32 = 0x7fffffff
} texkit_shell_kind;

typedef enum texkit_shell_verdict {
    TEXKIT_SHELL_DENY  = 0, /* refuse; engine behaves as if shell-escape off */
    TEXKIT_SHELL_ALLOW = 1, /* run it (engine proceeds to ->execute)        */
    TEXKIT_SHELL_VERDICT_FORCE_INT32 = 0x7fffffff
} texkit_shell_verdict;

typedef struct texkit_shell_result {
    int exit_code; /* process exit status; 0 == success by convention */
    int ran;       /* 1 if the command was actually launched, else 0  */
} texkit_shell_result;

/* Shell-escape seam, size-versioned. Two-level nullability:
 *   authorize == NULL  => the bridge treats every request as DENY (inert
 *                         sandbox default; TeX sees shell-escape disabled);
 *   authorize ALLOW + execute == NULL => no-op success (ran=0, exit_code=0):
 *                         a host that authorizes but supplies no runner
 *                         effectively dry-runs.
 * For TEXKIT_SHELL_PIPE_IN on ALLOW, execute MUST surface the child's stdout
 * as a readable input handle via *pipe_out (with *pipe_vtable) so the engine
 * \inputs it through the same byte-reader path; the engine OWNS that handle
 * and calls pipe_vtable->close exactly once on every path. For WRITE18,
 * pipe_out/pipe_vtable are ignored (pass NULL). cmd is NUL-terminated UTF-8;
 * cmd_len excludes the terminator. execute returns TEXKIT_OK on a clean
 * launch regardless of the command's own exit code, or an error status if
 * the launch itself failed. userdata is opaque host state. */
typedef struct texkit_shell_hooks {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;

    TEXKIT_FNPTR(texkit_shell_verdict, authorize,
                 (void *userdata, texkit_shell_kind kind,
                  const char *cmd, size_t cmd_len));

    TEXKIT_FNPTR(texkit_status, execute,
                 (void *userdata, texkit_shell_kind kind,
                  const char *cmd, size_t cmd_len,
                  texkit_shell_result *out,
                  texkit_input_handle **pipe_out,
                  const texkit_input_vtable **pipe_vtable));
} texkit_shell_hooks;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_SHELL_H */
