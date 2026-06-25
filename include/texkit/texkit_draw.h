#ifndef TEXKIT_DRAW_H
#define TEXKIT_DRAW_H
#include "texkit_abi.h"
#include "texkit_status.h"
#ifdef __cplusplus
extern "C" {
#endif

/* VISUAL node kinds reached in the output traversal - NOT the engine's full
 * internal taxonomy. The bridge maps internal types (hlist/vlist/rule/glyph/
 * native_word/whatsit/...) onto this stable, ABI-frozen set so the public
 * surface survives Layer-1 regeneration. Unknown future kinds map to OTHER.
 * int32-pinned. */
typedef enum texkit_node_kind {
    TEXKIT_NODE_OTHER   = 0, TEXKIT_NODE_HLIST = 1, TEXKIT_NODE_VLIST = 2,
    TEXKIT_NODE_RULE    = 3, TEXKIT_NODE_GLYPH = 4, TEXKIT_NODE_TEXT  = 5,
    TEXKIT_NODE_GLUE    = 6, TEXKIT_NODE_KERN  = 7, TEXKIT_NODE_LEADERS = 8,
    TEXKIT_NODE_SPECIAL = 9, TEXKIT_NODE_IMAGE = 10,
    TEXKIT_NODE_FORCE_INT32 = 0x7fffffff
} texkit_node_kind;

/* One glyph within a TEXT run. Offsets are RELATIVE to the run origin (the
 * node's cur_h/cur_v), in sp, matching XeTeX's native_word_node offset
 * arrays. glyph_id is the font's internal glyph index (NOT a codepoint) and
 * is uint32_t: OpenType/XeTeX glyph indices in large CJK fonts exceed 16
 * bits. */
typedef struct texkit_glyph {
    uint32_t  glyph_id;   /* font-internal glyph index */
    texkit_sp x_offset;   /* dx from run origin, sp */
    texkit_sp y_offset;   /* dy from run origin, sp (down positive) */
    texkit_sp advance;    /* horizontal advance, sp */
} texkit_glyph;

/* Font identity on GLYPH/TEXT nodes. font_id is the engine's internal font
 * number (stable within one run, dense, usable as a host array index); the
 * SAME id appears in declare_font. at_size is the font at-size in sp. */
typedef struct texkit_font_ref {
    int32_t   font_id;
    texkit_sp at_size;
} texkit_font_ref;

/* One node serialization event. Fields not meaningful for a kind are zero.
 * x/y are ABSOLUTE device-frame position in sp (live cur_h/cur_v); origin is
 * page top-left, x rightward, y downward - the bridge normalizes XeTeX's
 * baseline convention into this frame so every host agrees. w/h/d are width/
 * height-above-baseline/depth-below-baseline in sp. tag is the semantic
 * provenance token and tag_id the specific command-invocation id, together
 * mapping a region to a specific command invocation, not just a category;
 * TEXKIT_TAG_NONE / 0 if never stamped. glyphs is engine-owned and
 * valid only for the call. */
typedef struct texkit_draw_node {
    texkit_node_kind kind;
    texkit_sp        x, y;      /* absolute device position, sp */
    texkit_sp        w, h, d;   /* width / height / depth, sp */
    texkit_tag       tag;       /* semantic provenance, or TEXKIT_TAG_NONE */
    uint32_t         tag_id;    /* specific command-invocation id, or 0 */

    texkit_font_ref     font;        /* GLYPH/TEXT */
    const texkit_glyph *glyphs;      /* engine-owned, call-lifetime */
    uint32_t            glyph_count; /* >=1 for GLYPH, run length for TEXT */

    const char         *text;     /* SPECIAL/IMAGE: \special text / filename */
    uint32_t            text_len;
} texkit_draw_node;

typedef struct texkit_page_info {
    uint32_t  page_index;  /* 0-based shipout ordinal within this run */
    int32_t   tex_count0;  /* TeX's \count0 (conventional page number) */
    texkit_sp page_width;  /* media width, sp */
    texkit_sp page_height; /* media height, sp */
} texkit_page_info;

/* Host response to a node/page callback: continue, or abort the run cleanly
 * (surfaces as TEXKIT_ABORTED from texkit_run). int32-pinned. */
typedef enum texkit_draw_flow {
    TEXKIT_DRAW_CONTINUE = 0,
    TEXKIT_DRAW_ABORT    = 1,
    TEXKIT_DRAW_FLOW_FORCE_INT32 = 0x7fffffff
} texkit_draw_flow;

/* Draw backend, size-versioned. NULL table => shipout still runs but emits
 * nothing (inert). Individual NULL fields are skipped. Call order per shipped
 * page: begin_page, emit_node 0..N in traversal order, end_page. declare_font
 * fires the first time a font_id is about to appear in node payloads, letting
 * the host map font_id -> face before glyphs arrive. All pointer payloads are
 * valid only for the call (copy what you keep). userdata is opaque host
 * state. */
typedef struct texkit_draw_hooks {
    size_t   struct_size;
    uint32_t struct_version;
    void    *userdata;

    TEXKIT_FNPTR(texkit_draw_flow, begin_page, (void *userdata, const texkit_page_info *page));
    TEXKIT_FNPTR(texkit_draw_flow, emit_node,  (void *userdata, const texkit_draw_node *node));
    TEXKIT_FNPTR(texkit_draw_flow, end_page,   (void *userdata, const texkit_page_info *page));
    TEXKIT_FNPTR(void, declare_font,
                 (void *userdata, const texkit_font_ref *font,
                  const char *face_postscript_name, size_t name_len));
} texkit_draw_hooks;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_DRAW_H */
