/* Phase 1.2/1.3 — the web2c de-globalization codegen, as a self-contained,
 * testable filter. The core function `deglob_prologue()` is copy-pasteable
 * into texk/web2c/web2c/splitup.c (it replaces the EXTERN prologue loop).
 *
 * It reads the generated C prologue on stdin (everything up to the
 * `#include "<prog>coerce.h"` line) and, instead of prefixing each top-level
 * global declaration with "EXTERN ", it:
 *   - emits typedefs / #defines / comments / braces verbatim at file scope,
 *   - renames each global declarator `name` -> `s_name` and collects it as a
 *     field of `struct xetex_context`,
 *   - emits `#define name (xetex_tls_ctx->s_name)` for each, so every existing
 *     accessor/offset macro composes for free (proved by offset_macro_spike.c).
 *
 * Usage (filter):  ./splitup_xform <coercefile>   < prologue   > xetexd_fragment.h
 *
 * Build: cc -std=c11 -Wall -Wextra -Wpedantic -Werror splitup_xform.c -o splitup_xform */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Parse one logical declaration `acc` (may span multiple lines): locate the
 * declarator identifier, write the renamed struct field to `sout` and the
 * accessor macro to `dout`. Returns 0 ok, -1 unparseable, -2 multi-declarator
 * (a top-level comma — web2c never emits these for globals; fail loudly). */
static int emit_field_and_macro(const char *acc, FILE *sout, FILE *dout) {
    const char *p = strpbrk(acc, "[;");      /* end of declarator-id region */
    const char *e, *s, *c;
    if (!p) return -1;
    for (c = acc; c < p; ++c) if (*c == ',') return -2;
    e = p;
    while (e > acc && isspace((unsigned char)e[-1])) --e;     /* back over ws */
    s = e;
    while (s > acc && (isalnum((unsigned char)s[-1]) || s[-1] == '_')) --s; /* the id */
    if (s == e) return -1;
    /* field:  "  " <type+stars (acc..s)> "s_" <name (s..e)> <tail (e..)>   */
    fprintf(sout, "  %.*ss_%.*s%s",
            (int)(s - acc), acc, (int)(e - s), s, e);
    /* macro:  #define <name> (xetex_tls_ctx->s_<name>)                     */
    fprintf(dout, "#define %.*s (xetex_tls_ctx->s_%.*s)\n",
            (int)(e - s), s, (int)(e - s), s);
    return 0;
}

/* Replaces splitup.c's prologue `while (fgets ...)` loop. Reads stdin until
 * the coerce.h include; writes the de-globalized prologue to `out`. */
static void deglob_prologue(FILE *in, FILE *out,
                            const char *coerce, size_t coerce_len) {
    char buffer[4096];
    char acc[16384];
    int accumulating = 0;
    FILE *sout = tmpfile();   /* collected struct fields */
    FILE *dout = tmpfile();   /* collected accessor macros */
    int ch, parsed_coerce = 0;

    if (!sout || !dout) { fprintf(stderr, "splitup: tmpfile failed\n"); exit(1); }
    acc[0] = '\0';

    while (fgets(buffer, sizeof buffer, in)) {
        if (strlen(buffer) >= 10 && strncmp(&buffer[10], coerce, coerce_len) == 0) {
            parsed_coerce = 1;
            break;                              /* end of prologue */
        }
        if (accumulating) {
            strncat(acc, buffer, sizeof(acc) - strlen(acc) - 1);
            if (strchr(buffer, ';')) {
                int r = emit_field_and_macro(acc, sout, dout);
                if (r < 0) { fprintf(stderr, "splitup: cannot de-globalize: %s%s\n",
                                     acc, r == -2 ? "(multi-declarator)" : ""); exit(1); }
                accumulating = 0; acc[0] = '\0';
            }
            continue;
        }
        if (buffer[0] == '#' || buffer[0] == '\n' || buffer[0] == '}'
            || buffer[0] == '/' || buffer[0] == ' '
            || strncmp(buffer, "typedef", 7) == 0) {
            fputs(buffer, out);                 /* verbatim at file scope */
            continue;
        }
        /* a global declaration starts here */
        strncpy(acc, buffer, sizeof(acc) - 1); acc[sizeof(acc) - 1] = '\0';
        if (strchr(buffer, ';')) {
            int r = emit_field_and_macro(acc, sout, dout);
            if (r < 0) { fprintf(stderr, "splitup: cannot de-globalize: %s%s\n",
                                 acc, r == -2 ? "(multi-declarator)" : ""); exit(1); }
            acc[0] = '\0';
        } else {
            accumulating = 1;
        }
    }

    /* Emit the per-instance context struct + the thread-local pointer + the
     * accessor macros, in place of the EXTERN block. */
    fputs("\n/* --- TeXkit de-globalization (web2c-tls-context) --- */\n", out);
    fputs("typedef struct xetex_context {\n", out);
    rewind(sout); while ((ch = fgetc(sout)) != EOF) fputc(ch, out);
    fputs("} xetex_context;\n", out);
    fputs("#ifndef XETEX_THREAD_LOCAL\n"
          "# if defined(__cplusplus)\n"
          "#  define XETEX_THREAD_LOCAL thread_local\n"
          "# elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L\n"
          "#  define XETEX_THREAD_LOCAL _Thread_local\n"
          "# else\n#  define XETEX_THREAD_LOCAL\n# endif\n#endif\n", out);
    fputs("extern XETEX_THREAD_LOCAL xetex_context *xetex_tls_ctx;\n", out);
    rewind(dout); while ((ch = fgetc(dout)) != EOF) fputc(ch, out);
    fputs("/* --- end de-globalization --- */\n", out);

    if (parsed_coerce) fputs(buffer, out);      /* the coerce.h include line */
    else { fprintf(stderr, "splitup: no coerce include found\n"); exit(1); }

    fclose(sout); fclose(dout);
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s <coercefile>\n", argv[0]); return 2; }
    deglob_prologue(stdin, stdout, argv[1], strlen(argv[1]));
    return 0;
}
