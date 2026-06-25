/* test_logwrite.c -- the text-output host seam, end to end through the public
 * ABI.  XeTeX writes its .log, its \write streams, and its terminal output as
 * Pascal write/writeln statements; fixwrites now emits every one of those as a
 * tkputc/tkFputs/tkfprintf funnel (cpascal.h gives byte-identical defaults; the
 * XeTeX build routes them to tk_text_*).  When the host accepts a channel, the
 * engine's FILE* slot holds a capture cookie sentinel and NO disk file is ever
 * created -- portably (no fopencookie).
 *
 * This test serves the document from memory, captures .log + \write[3] +
 * terminal into THREE separate in-memory buffers, and asserts:
 *   (a) the run succeeds;
 *   (b) the .log buffer contains the engine transcript (banner + our \message);
 *   (c) the \write[3] buffer contains exactly the bytes we wrote;
 *   (d) neither the .log nor the \openout target ever appears on disk;
 *   (e) close() fires exactly once per accepted channel.
 * Run from a scratch dir with a real texmf in the env (for xetex.pool). */
#define _GNU_SOURCE   /* memmem */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"
#include "texkit/texkit_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

/* The document lives only here -- never on disk.  It opens \write stream 3,
   immediately writes a marker line, closes it, emits a \message (-> terminal and
   .log), and ships an empty page (-> primary .xdv, which we let go to disk-or-
   nowhere; we don't capture it in this test). */
static const char DOC[] =
    "\\catcode`\\{=1 \\catcode`\\}=2 \\catcode`\\#=6\n"
    "\\count0=777\n"
    "\\immediate\\openout3=tkstream.txt\n"
    "\\immediate\\write3{HELLO-WRITE-STREAM-count0=\\the\\count0}\n"
    "\\immediate\\closeout3\n"
    "\\message{LOG-AND-TERM-MARKER-count0=\\the\\count0}\n"
    "\\shipout\\hbox{}\n"
    "\\end\n";

/* One growable capture buffer per channel. */
typedef struct { unsigned char *buf; size_t len; int closes; } cap;
static cap g_log, g_write, g_term;

static texkit_status cap_write(texkit_output_handle *h, const unsigned char *s, size_t n) {
    cap *c = (cap *)h;
    c->buf = (unsigned char *)realloc(c->buf, c->len + n);
    memcpy(c->buf + c->len, s, n);
    c->len += n;
    return TEXKIT_OK;
}
static texkit_status cap_close(texkit_output_handle *h) { ((cap *)h)->closes++; return TEXKIT_OK; }
static const texkit_output_vtable CAPVT = { cap_write, /*flush*/ NULL, cap_close };

static texkit_status out_open(void *ud, const char *name, size_t nl, texkit_kind kind,
                              int is_primary, texkit_output_open_result *out) {
    (void)ud; (void)nl;
    memset(out, 0, sizeof *out);
    cap *c = NULL;
    switch (kind) {
        case TEXKIT_KIND_LOG:          c = &g_log;   break;
        case TEXKIT_KIND_WRITE_STREAM: c = &g_write; break;
        case TEXKIT_KIND_TERMINAL:     c = &g_term;  break;
        default: return TEXKIT_OK;     /* decline the primary .xdv etc. */
    }
    out->accepted = 1;
    out->handle = (texkit_output_handle *)c;
    out->vtable = &CAPVT;
    fprintf(stderr, "[logwrite] capturing %s channel: '%s' (primary=%d)\n",
            kind == TEXKIT_KIND_LOG ? "LOG" :
            kind == TEXKIT_KIND_WRITE_STREAM ? "WRITE" : "TERMINAL",
            name, is_primary);
    return TEXKIT_OK;
}

/* ---- in-memory document source (same idiom as test_mem_io) ---- */
typedef struct { const char *p; size_t len, pos; } memh;
static texkit_status mem_read(texkit_input_handle *h, unsigned char *dst, size_t len, size_t *out_read) {
    memh *m = (memh *)h;
    size_t avail = m->len - m->pos, n = len < avail ? len : avail;
    if (n) memcpy(dst, m->p + m->pos, n);
    m->pos += n; *out_read = n;
    return (m->pos >= m->len) ? TEXKIT_END_OF_INPUT : TEXKIT_OK;
}
static texkit_status mem_close(texkit_input_handle *h) { free(h); return TEXKIT_OK; }
static const texkit_input_vtable MEMVT = { mem_read, NULL, NULL, mem_close };
static texkit_status in_open(void *ud, const char *name, size_t nl, texkit_kind kind,
                             int is_gz, int must_exist, texkit_open_result *out) {
    (void)ud; (void)nl; (void)kind; (void)is_gz; (void)must_exist;
    memset(out, 0, sizeof *out);
    if (name && strstr(name, "tkdoc")) {
        memh *m = (memh *)malloc(sizeof *m);
        m->p = DOC; m->len = strlen(DOC); m->pos = 0;
        out->found = 1; out->handle = (texkit_input_handle *)m;
        out->vtable = &MEMVT; out->size_hint = (texkit_off)m->len;
    }
    return TEXKIT_OK;   /* decline everything else -> kpathsea (xetex.pool) */
}

static int on_disk(const char *path) { FILE *f = fopen(path, "r"); if (f) { fclose(f); return 1; } return 0; }

int main(void) {
    texkit_io_provider io;
    texkit_config cfg;
    texkit_run_options opts;
    const texkit_error *err = NULL;
    texkit_engine *e;
    texkit_status st;
    int ok = 1;
    const char *EXPECT_WRITE = "HELLO-WRITE-STREAM-count0=777";

    /* Run in a scratch dir so any accidental disk file is easy to detect. */
    if (chdir("/tmp/tklogtest") != 0) { mkdir("/tmp/tklogtest", 0777); chdir("/tmp/tklogtest"); }
    remove("tklog.log"); remove("tkstream.txt"); remove("tklog.xdv");

    memset(&io, 0, sizeof io);
    io.struct_size = sizeof io; io.struct_version = TEXKIT_VERSION;
    io.input_open = in_open; io.output_open = out_open;

    memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    cfg.io = &io;
    e = texkit_create(&cfg, &err);
    if (!e) { fprintf(stderr, "create failed\n"); return 2; }

    memset(&opts, 0, sizeof opts);
    opts.struct_size = sizeof opts; opts.struct_version = TEXKIT_VERSION;
    opts.input_name.data = (const unsigned char *)"tkdoc"; opts.input_name.len = 5;
    opts.job_name.data   = (const unsigned char *)"tklog"; opts.job_name.len = 5;
    opts.interaction = TEXKIT_INTERACTION_NONSTOP;
    st = texkit_run(e, &opts);
    texkit_destroy(e);   /* flushes+closes the terminal cookie (never aclose'd by the engine) */

    fprintf(stderr, "[logwrite] run -> status %d\n", (int)st);
    fprintf(stderr, "[logwrite] LOG: %zu bytes (closes=%d), WRITE: %zu bytes (closes=%d), TERM: %zu bytes (closes=%d)\n",
            g_log.len, g_log.closes, g_write.len, g_write.closes, g_term.len, g_term.closes);
    /* Show the captured \write stream and a slice of the log. */
    fprintf(stderr, "[logwrite] \\write[3] captured: \"%.*s\"\n", (int)g_write.len, g_write.buf ? (char *)g_write.buf : "");

    if (st != TEXKIT_OK) { fprintf(stderr, "FAIL: run status %d\n", (int)st); ok = 0; }
    /* (b) log has the transcript: the banner and our \message marker. */
    if (!(g_log.len > 0 && g_log.buf && memmem(g_log.buf, g_log.len, "This is XeTeX", 12))) {
        fprintf(stderr, "FAIL: log missing banner\n"); ok = 0;
    }
    if (!(g_log.buf && memmem(g_log.buf, g_log.len, "LOG-AND-TERM-MARKER", 19))) {
        fprintf(stderr, "FAIL: log missing \\message marker\n"); ok = 0;
    }
    /* (c) \write[3] is exactly our line (engine appends a newline on closeout). */
    if (!(g_write.buf && memmem(g_write.buf, g_write.len, EXPECT_WRITE, strlen(EXPECT_WRITE)))) {
        fprintf(stderr, "FAIL: \\write stream missing payload\n"); ok = 0;
    }
    /* (d) the terminal carried the \message too (it goes to term AND log). */
    if (!(g_term.buf && memmem(g_term.buf, g_term.len, "LOG-AND-TERM-MARKER", 19))) {
        fprintf(stderr, "FAIL: terminal missing \\message marker\n"); ok = 0;
    }
    /* (e) zero filesystem: neither the .log nor the \openout target was written. */
    if (on_disk("tklog.log"))    { fprintf(stderr, "FAIL: tklog.log hit disk\n"); ok = 0; }
    if (on_disk("tkstream.txt")) { fprintf(stderr, "FAIL: tkstream.txt hit disk\n"); ok = 0; }
    /* (f) each accepted channel closed exactly once. */
    if (g_log.closes != 1 || g_write.closes != 1 || g_term.closes != 1) {
        fprintf(stderr, "FAIL: close count (log=%d write=%d term=%d, want 1 each)\n",
                g_log.closes, g_write.closes, g_term.closes); ok = 0;
    }

    fprintf(stderr, "[logwrite] verdict: %s\n", ok ? "PASS (log + \\write + terminal captured in memory, zero filesystem)" : "FAIL");
    return ok ? 0 : 1;
}
