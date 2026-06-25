/* std_log_stdio.c - Layer-4 diagnostics sink routing to stdio. */
#include "texkit/texkit_std.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>

/* Clamp a counted length to a non-negative int for printf's "%.*s" precision
 * (a length-counted, possibly non-NUL-terminated UTF-8 field). */
static int clamp_int(size_t v) { return v > (size_t)INT_MAX ? INT_MAX : (int)v; }

static void TEXKIT_CALL emit(void *userdata, const texkit_diag *e) {
    FILE *out;
    (void)userdata;
    if (!e || !e->message) return;
    out = (e->severity >= TEXKIT_SEV_WARNING) ? stderr : stdout;
    if (e->locus && e->locus->line > 0) {
        /* Drive the placeholder width and the pointer off the SAME NULL test:
         * a non-NULL but empty (name_len==0) name must print %.0s, never read a
         * byte of a zero-length buffer. */
        const char *nm = e->locus->name ? e->locus->name : "?";
        int nl = e->locus->name ? clamp_int(e->locus->name_len) : 1;
        fprintf(out, "%.*s:%d: ", nl, nm, e->locus->line);
    }
    fprintf(out, "%.*s\n", clamp_int(e->message_len), e->message);
    {
        size_t i;
        for (i = 0; i < e->tex_help_count; ++i)
            if (e->tex_help && e->tex_help[i])
                fprintf(out, "    %s\n", e->tex_help[i]);
    }
}

static texkit_error_action TEXKIT_CALL prompt(void *userdata, const texkit_diag *e) {
    (void)userdata; (void)e;
    return TEXKIT_ERR_ACTION_CONTINUE; /* no tty: scroll past every error */
}

texkit_log_sink TEXKIT_CALL texkit_std_log_stdio(void) {
    texkit_log_sink s;
    memset(&s, 0, sizeof(s));
    s.struct_size    = sizeof(s);
    s.struct_version = TEXKIT_VERSION;
    s.userdata       = NULL;
    s.emit           = emit;
    s.prompt         = prompt;
    return s;
}
