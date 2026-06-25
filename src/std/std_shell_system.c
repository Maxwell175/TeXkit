/* std_shell_system.c - Layer-4 shell-escape via the C runtime.
 *
 * DANGEROUS BY DESIGN. Installing this authorizes and runs EVERY \write18 and
 * \input "|cmd". It exists so a host that explicitly wants unrestricted
 * shell-escape can opt in; a sandbox host simply leaves the seam null (denied)
 * or installs an authorize() that vets commands. The pipe-in path wraps
 * popen()'s stream as a normal texkit_input_handle so the engine reads it
 * through the one byte-reader path with exactly-one-close semantics. */
#define _POSIX_C_SOURCE 200809L
#include "texkit/texkit_std.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Our concrete handle for a popen() stream. The engine treats
 * texkit_input_handle as opaque and only passes it back to our vtable. */
typedef struct pipe_handle { FILE *f; } pipe_handle;

static texkit_status TEXKIT_CALL pipe_read(texkit_input_handle *h,
                                           unsigned char *dst, size_t len,
                                           size_t *out_read) {
    pipe_handle *p = (pipe_handle *)h;
    size_t n = fread(dst, 1, len, p->f);
    if (out_read) *out_read = n;
    if (n == len) return TEXKIT_OK;
    if (feof(p->f)) return TEXKIT_END_OF_INPUT;
    if (ferror(p->f)) return TEXKIT_ERR_IO;
    return TEXKIT_OK;
}
static texkit_status TEXKIT_CALL pipe_close(texkit_input_handle *h) {
    pipe_handle *p = (pipe_handle *)h;
    if (p) {
        if (p->f) pclose(p->f);
        free(p);
    }
    return TEXKIT_OK;
}
static const texkit_input_vtable pipe_vtable_inst = {
    pipe_read, NULL /*seek: not seekable*/, NULL /*size: unknown*/, pipe_close
};

static texkit_shell_verdict TEXKIT_CALL
authorize(void *userdata, texkit_shell_kind kind, const char *cmd, size_t cmd_len) {
    (void)userdata; (void)kind; (void)cmd; (void)cmd_len;
    return TEXKIT_SHELL_ALLOW; /* opt-in: allow everything */
}

static texkit_status TEXKIT_CALL
execute(void *userdata, texkit_shell_kind kind, const char *cmd, size_t cmd_len,
        texkit_shell_result *out, texkit_input_handle **pipe_out,
        const texkit_input_vtable **pipe_vtable) {
    (void)userdata; (void)cmd_len;
    if (out) { out->ran = 0; out->exit_code = 0; }
    if (pipe_out) *pipe_out = NULL;
    if (pipe_vtable) *pipe_vtable = NULL;
    if (!cmd) return TEXKIT_ERR_INVALID_ARGUMENT;

    if (kind == TEXKIT_SHELL_PIPE_IN) {
        pipe_handle *p = (pipe_handle *)malloc(sizeof(*p));
        if (!p) return TEXKIT_ERR_OUT_OF_MEMORY;
        p->f = popen(cmd, "r");
        if (!p->f) { free(p); return TEXKIT_ERR_SHELL; }
        if (pipe_out) *pipe_out = (texkit_input_handle *)p;
        if (pipe_vtable) *pipe_vtable = &pipe_vtable_inst;
        if (out) out->ran = 1;
        return TEXKIT_OK;
    }

    /* WRITE18: run synchronously. exit_code is the raw system() status. */
    {
        int rc = system(cmd);
        if (out) { out->ran = 1; out->exit_code = rc; }
        return TEXKIT_OK;
    }
}

texkit_shell_hooks TEXKIT_CALL texkit_std_shell_system(void) {
    texkit_shell_hooks s;
    memset(&s, 0, sizeof(s));
    s.struct_size    = sizeof(s);
    s.struct_version = TEXKIT_VERSION;
    s.userdata       = NULL;
    s.authorize      = authorize;
    s.execute        = execute;
    return s;
}
