#ifndef TEXKIT_IO_H
#define TEXKIT_IO_H
#include "texkit_abi.h"
#include "texkit_status.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ===== SEAM #1 - INPUT =====
 * Per-handle read vtable returned from input_open (true ttbc model): lets
 * heterogeneous backings (mmap, decompressor, in-memory blob, pipe) coexist.
 * The host typically returns a pointer to one static const instance shared
 * by all handles of a backing kind. On read() the CORE owns dst and the host
 * fills it. LIFETIME (uniform for ALL handle-producing seams - input, font
 * bytes, shell pipe_out): exactly ONE close() per successful open on EVERY
 * path (normal, error, teardown, longjmp); no vtable call after close(). */
typedef struct texkit_input_vtable {
    /* Read up to len bytes into dst; set *out_read to bytes actually read.
     * Return TEXKIT_OK (>=0 read, more may remain), TEXKIT_END_OF_INPUT
     * (exhausted; *out_read may be a short tail or 0), or TEXKIT_ERR_IO. A
     * short read without EOF is allowed; the core calls again. Must not be
     * NULL. */
    TEXKIT_FNPTR(texkit_status, read,
                 (texkit_input_handle *h, unsigned char *dst, size_t len,
                  size_t *out_read));
    /* Reposition; write resulting absolute offset to *out_pos. MAY be NULL:
     * a non-seekable host (pipe, on-demand fetch) sets NULL and the core
     * treats the handle as forward-only. Kinds needing random access (.fmt
     * undump, .tfm) on a NULL-seek handle surface TEXKIT_ERR_UNSUPPORTED
     * rather than silently corrupting. */
    TEXKIT_FNPTR(texkit_status, seek,
                 (texkit_input_handle *h, texkit_off offset, texkit_seek whence,
                  texkit_off *out_pos));
    /* Total size if cheaply known else -1 (used to slurp .fmt/.tfm in one
     * allocation). NULL is equivalent to returning -1. */
    TEXKIT_FNPTR(texkit_off, size, (texkit_input_handle *h));
    /* Release the handle; called EXACTLY ONCE per successful open on every
     * path. After it returns the token is dead. Must not be NULL. */
    TEXKIT_FNPTR(texkit_status, close, (texkit_input_handle *h));
} texkit_input_vtable;

/* Result of an input open. Keeps 'absent, fine' vs 'absent, error' OUT of
 * the status channel:
 *   found == 0 -> name does not resolve; NOT an error. \openin's test goes
 *                 false; a required \input raises a normal TeX file error.
 *   found != 0 -> handle+vtable valid; the core owns the read side and WILL
 *                 call vtable->close exactly once.
 * size_hint mirrors what vtable->size would report (-1 unknown).
 * resolved_name (optional) reports provenance (\input echo) WITHOUT making
 * names paths; borrowed host-owned UTF-8 valid until close, copied by core. */
typedef struct texkit_open_result {
    int                        found;          /* 0 = not found (inert/ok).  */
    texkit_input_handle       *handle;         /* host token; valid iff found.*/
    const texkit_input_vtable *vtable;         /* read ops; valid iff found.  */
    texkit_off                 size_hint;      /* bytes if known else -1.     */
    const char                *resolved_name;  /* optional UTF-8 provenance.  */
    size_t                     resolved_name_len;
} texkit_open_result;

/* ===== SEAM #2 - OUTPUT ===== */
typedef struct texkit_output_vtable {
    /* Write exactly len bytes. Fully succeeds or fails (IO); TeX's \write
     * layer cannot recover a short write, so the core tracks no count. */
    TEXKIT_FNPTR(texkit_status, write,
                 (texkit_output_handle *h, const unsigned char *src, size_t len));
    /* Flush buffered bytes. MAY be NULL (no-op). */
    TEXKIT_FNPTR(texkit_status, flush, (texkit_output_handle *h));
    /* Finalize+release; called EXACTLY ONCE per successful open on every
     * path; implies a final flush. Must not be NULL. */
    TEXKIT_FNPTR(texkit_status, close, (texkit_output_handle *h));
} texkit_output_vtable;

/* accepted == 0 is output's analogue of found==0: the host declined this
 * stream (sandbox policy, read-only cache, unknown kind); the core then
 * DISCARDS all writes - inert, not fatal. */
typedef struct texkit_output_open_result {
    int                         accepted; /* 0 = refused (writes discarded). */
    texkit_output_handle       *handle;   /* host token; valid iff accepted. */
    const texkit_output_vtable *vtable;   /* write ops; valid iff accepted.  */
} texkit_output_open_result;

/* Combined file-I/O provider table, size-versioned. Both opens are ONE
 * atomic host decision (resolve+open). name is opaque NUL-terminated UTF-8
 * (length also supplied) with NO path semantics, interpreted with kind.
 * is_gz is a hint (engine believes bytes are gzip). must_exist distinguishes
 * probes (\openin) from required inputs but NEVER changes the protocol: a
 * missing name is ALWAYS found=0. is_primary marks the engine's principal
 * artifact (.xdv/.pdf shipout target). The open functions' RETURN status
 * reports HOST-INTERNAL failure only (NOMEM/PERMISSION); a plain miss/refuse
 * is TEXKIT_OK + found/accepted=0. NULL input_open => every open misses;
 * NULL output_open => every write discarded; the whole NULL table => inert.
 * userdata is threaded verbatim - no globals. */
typedef struct texkit_io_provider {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;

    TEXKIT_FNPTR(texkit_status, input_open,
                 (void *userdata, const char *name, size_t name_len,
                  texkit_kind kind, int is_gz, int must_exist,
                  texkit_open_result *out));

    TEXKIT_FNPTR(texkit_status, output_open,
                 (void *userdata, const char *name, size_t name_len,
                  texkit_kind kind, int is_primary,
                  texkit_output_open_result *out));
} texkit_io_provider;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_IO_H */
