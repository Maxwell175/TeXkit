/* std_io_posix.c - Layer-4 disk file provider over ISO stdio, rooted at a
 * directory. Intentionally NOT kpathsea: it resolves `root/name` directly with
 * no texmf search-path logic (a kpathsea-backed resolver, and its quarantined
 * global state, is a separate component). On a failed open, inputs report
 * 'absent, fine' and outputs report 'declined' - never fatal by default. */
/* Large-file clean: texkit_off is int64_t and the ABI notes aux files can
 * exceed 2 GiB, so 64-bit offsets must round-trip. Define before any system
 * header so off_t is 64-bit even on 32-bit POSIX, and use fseeko/ftello
 * (POSIX) / _fseeki64/_ftelli64 (Windows) instead of long-based fseek/ftell. */
#if !defined(_WIN32)
#  ifndef _FILE_OFFSET_BITS
#    define _FILE_OFFSET_BITS 64
#  endif
#  ifndef _POSIX_C_SOURCE
#    define _POSIX_C_SOURCE 200809L
#  endif
#endif
#include "texkit/texkit_std.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#  include <sys/types.h>   /* off_t */
#endif

#if defined(_WIN32)
#  define TK_FSEEK(f, off, whence) _fseeki64((f), (off), (whence))
#  define TK_FTELL(f)              _ftelli64(f)
typedef __int64 tk_off;
#else
#  define TK_FSEEK(f, off, whence) fseeko((f), (off), (whence))
#  define TK_FTELL(f)              ftello(f)
typedef off_t tk_off;
#endif

struct texkit_std_posix { char *root; size_t root_len; };

typedef struct file_handle { FILE *f; } file_handle;

/* ---- input vtable (read/seek/size/close over a FILE*) ---- */
static texkit_status TEXKIT_CALL f_read(texkit_input_handle *h, unsigned char *dst,
                                        size_t len, size_t *out_read) {
    file_handle *fh = (file_handle *)h;
    size_t n = fread(dst, 1, len, fh->f);
    if (out_read) *out_read = n;
    if (n == len) return TEXKIT_OK;
    if (feof(fh->f)) return TEXKIT_END_OF_INPUT;
    if (ferror(fh->f)) return TEXKIT_ERR_IO;
    return TEXKIT_OK;
}
static texkit_status TEXKIT_CALL f_seek(texkit_input_handle *h, texkit_off offset,
                                        texkit_seek whence, texkit_off *out_pos) {
    file_handle *fh = (file_handle *)h;
    int w = (whence == TEXKIT_SEEK_CUR) ? SEEK_CUR
          : (whence == TEXKIT_SEEK_END) ? SEEK_END : SEEK_SET;
    if (TK_FSEEK(fh->f, (tk_off)offset, w) != 0) return TEXKIT_ERR_IO;
    if (out_pos) *out_pos = (texkit_off)TK_FTELL(fh->f);
    return TEXKIT_OK;
}
static texkit_off TEXKIT_CALL f_size(texkit_input_handle *h) {
    file_handle *fh = (file_handle *)h;
    tk_off cur = TK_FTELL(fh->f), end;
    if (cur < 0 || TK_FSEEK(fh->f, 0, SEEK_END) != 0) return -1;
    end = TK_FTELL(fh->f);
    if (TK_FSEEK(fh->f, cur, SEEK_SET) != 0) return -1;
    return (texkit_off)end;
}
static texkit_status TEXKIT_CALL f_close(texkit_input_handle *h) {
    file_handle *fh = (file_handle *)h;
    if (fh) { if (fh->f) fclose(fh->f); free(fh); }
    return TEXKIT_OK;
}
static const texkit_input_vtable f_in_vtable = { f_read, f_seek, f_size, f_close };

/* ---- output vtable (write/flush/close over a FILE*) ---- */
static texkit_status TEXKIT_CALL f_write(texkit_output_handle *h,
                                         const unsigned char *src, size_t len) {
    file_handle *fh = (file_handle *)h;
    if (len && fwrite(src, 1, len, fh->f) != len) return TEXKIT_ERR_IO;
    return TEXKIT_OK;
}
static texkit_status TEXKIT_CALL f_flush(texkit_output_handle *h) {
    file_handle *fh = (file_handle *)h;
    return (fflush(fh->f) == 0) ? TEXKIT_OK : TEXKIT_ERR_IO;
}
static texkit_status TEXKIT_CALL f_oclose(texkit_output_handle *h) {
    file_handle *fh = (file_handle *)h;
    if (fh) { if (fh->f) fclose(fh->f); free(fh); }
    return TEXKIT_OK;
}
static const texkit_output_vtable f_out_vtable = { f_write, f_flush, f_oclose };

/* ---- path join: root/name (or name if root empty). Caller frees. ---- */
static char *join(const texkit_std_posix *p, const char *name, size_t name_len) {
    char *path;
    if (p->root_len == 0) {
        path = (char *)malloc(name_len + 1);
        if (!path) return NULL;
        memcpy(path, name, name_len); path[name_len] = '\0';
        return path;
    }
    path = (char *)malloc(p->root_len + 1 + name_len + 1);
    if (!path) return NULL;
    memcpy(path, p->root, p->root_len);
    path[p->root_len] = '/';
    memcpy(path + p->root_len + 1, name, name_len);
    path[p->root_len + 1 + name_len] = '\0';
    return path;
}

static texkit_status TEXKIT_CALL prov_input_open(void *ud, const char *name,
        size_t name_len, texkit_kind kind, int is_gz, int must_exist,
        texkit_open_result *out) {
    texkit_std_posix *p = (texkit_std_posix *)ud;
    char *path; FILE *f; file_handle *fh;
    (void)kind; (void)is_gz; (void)must_exist;
    out->found = 0; out->handle = NULL; out->vtable = NULL;
    out->size_hint = -1; out->resolved_name = NULL; out->resolved_name_len = 0;
    path = join(p, name, name_len);
    if (!path) return TEXKIT_ERR_OUT_OF_MEMORY;
    f = fopen(path, "rb");
    free(path);
    if (!f) return TEXKIT_OK;                         /* absent, fine */
    fh = (file_handle *)malloc(sizeof(*fh));
    if (!fh) { fclose(f); return TEXKIT_ERR_OUT_OF_MEMORY; }
    fh->f = f;
    out->found = 1;
    out->handle = (texkit_input_handle *)fh;
    out->vtable = &f_in_vtable;
    out->size_hint = f_size((texkit_input_handle *)fh);
    return TEXKIT_OK;
}

static texkit_status TEXKIT_CALL prov_output_open(void *ud, const char *name,
        size_t name_len, texkit_kind kind, int is_primary,
        texkit_output_open_result *out) {
    texkit_std_posix *p = (texkit_std_posix *)ud;
    char *path; FILE *f; file_handle *fh;
    (void)kind; (void)is_primary;
    out->accepted = 0; out->handle = NULL; out->vtable = NULL;
    path = join(p, name, name_len);
    if (!path) return TEXKIT_ERR_OUT_OF_MEMORY;
    f = fopen(path, "wb");
    free(path);
    if (!f) return TEXKIT_OK;                         /* declined: writes dropped */
    fh = (file_handle *)malloc(sizeof(*fh));
    if (!fh) { fclose(f); return TEXKIT_ERR_OUT_OF_MEMORY; }
    fh->f = f;
    out->accepted = 1;
    out->handle = (texkit_output_handle *)fh;
    out->vtable = &f_out_vtable;
    return TEXKIT_OK;
}

texkit_std_posix *TEXKIT_CALL texkit_std_posix_new(const char *root) {
    texkit_std_posix *p = (texkit_std_posix *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (root && root[0]) {
        p->root_len = strlen(root);
        p->root = (char *)malloc(p->root_len + 1);
        if (!p->root) { free(p); return NULL; }
        memcpy(p->root, root, p->root_len + 1);
    }
    return p;
}

void TEXKIT_CALL texkit_std_posix_free(texkit_std_posix *p) {
    if (!p) return;
    free(p->root);
    free(p);
}

texkit_io_provider TEXKIT_CALL texkit_std_posix_provider(texkit_std_posix *p) {
    texkit_io_provider prov;
    memset(&prov, 0, sizeof(prov));
    prov.struct_size    = sizeof(prov);
    prov.struct_version = TEXKIT_VERSION;
    prov.userdata       = p;
    prov.input_open     = prov_input_open;
    prov.output_open    = prov_output_open;
    return prov;
}
