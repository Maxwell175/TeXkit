#ifndef TEXKIT_FONT_H
#define TEXKIT_FONT_H
#include "texkit_abi.h"
#include "texkit_status.h"
#include "texkit_io.h"   /* font bytes delivered as a texkit_input_handle */
#ifdef __cplusplus
extern "C" {
#endif

/* A by-name request as XeTeX parses \font\x="Family/ST:features". All string
 * fields are NUL-terminated UTF-8 (length also supplied); pointers are
 * engine-owned and valid only for the resolve call. is_filename is 1 for a
 * bracketed [path] request (which conventionally routes through the FILE I/O
 * seam, not here) so a discovery seam can decline it by reporting NOT_FOUND. */
typedef struct texkit_font_request {
    const char *name;     size_t name_len;     /* family or full font name   */
    const char *variant;  size_t variant_len;  /* style after '/', or NULL   */
    const char *features; size_t features_len; /* OT/Graphite features, NULL */
    double      at_size_pt;                     /* requested at-size pt, <=0 = unset */
    int         is_filename;                    /* 1 if a [filename] request  */
} texkit_font_request;

/* The concrete face the host resolved to. bytes is a readable input handle
 * delivering the font FILE; the engine reads and closes it via bytes_vtable
 * (exactly one close on every path, same rule as the file-input seam).
 * face_index selects a face inside a .ttc/.otc collection; variation_values
 * (num_variation_axes entries, fixed-point) carry a named/variable instance.
 * postscript_name is the stable identity the engine echoes for \fontname and
 * caching (borrowed; engine copies it). */
typedef struct texkit_font_face {
    texkit_input_handle       *bytes;        /* font-file source; engine closes*/
    const texkit_input_vtable *bytes_vtable; /* read/seek/size/close for bytes */
    uint32_t                   face_index;   /* index within a collection (0)  */
    const char                *postscript_name;
    size_t                     postscript_name_len;
    uint32_t                   num_variation_axes; /* 0 if not variable        */
    const int32_t             *variation_values;   /* fixed-point per axis, NULL*/
} texkit_font_face;

/* Discovery outcome - keeps 'absent, fine' distinct from 'present but
 * unreadable', mirroring the file seam's found/error distinction.
 * int32-pinned. The bridge maps NOT_FOUND -> undefined font (benign),
 * ERROR -> TEXKIT_ERR_FONT. */
typedef enum texkit_font_status {
    TEXKIT_FONT_RESOLVED  = 0, /* face filled in; engine proceeds          */
    TEXKIT_FONT_NOT_FOUND = 1, /* no such system font; undefined-font path */
    TEXKIT_FONT_ERROR     = 2, /* found but could not be opened (IO error) */
    TEXKIT_FONT_FORCE_INT32 = 0x7fffffff
} texkit_font_status;

/* Font-discovery seam, size-versioned. A strictly separate resolution path
 * from file I/O. NULL table OR NULL resolve => every by-name lookup returns
 * NOT_FOUND (inert: a core with no font seam finds no system fonts; docs
 * relying only on file-IO-supplied fonts still typeset). On RESOLVED the
 * host must have populated *face; the engine owns and closes face->bytes.
 * release_face (optional, NULL => nothing) releases host-side per-face state
 * AFTER the engine has finished instantiating the face (the byte handle is
 * closed separately via bytes_vtable). */
typedef struct texkit_font_hooks {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;

    TEXKIT_FNPTR(texkit_font_status, resolve,
                 (void *userdata, const texkit_font_request *req,
                  texkit_font_face *face));
    TEXKIT_FNPTR(void, release_face,
                 (void *userdata, texkit_font_face *face));
} texkit_font_hooks;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_FONT_H */
