/* texkit_rec_shim.c - C glue for the engine's shipout hook sites (in the
 * generated xetex0.c). The draw-seam bridge takes a fully-formed
 * texkit_draw_node / texkit_page_info; building those C structs inside WEB is
 * awkward, so these thin shims take scalar engine values, pack the ABI structs,
 * recover the live context from the thread-local xetex_tls_ctx, and call the
 * bridge. All ABI-struct knowledge stays in C. Compiled only with
 * TEXKIT_ENGINE_REAL (the body references the de-globalized xetex_context). */
#ifdef TEXKIT_ENGINE_REAL
#include "texkit_bridge.h"   /* bridge fns + xetex_context + xetex_tls_ctx (via xetexd.h) */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* XeTeX native font flags. getFontFilename (XeTeXLayoutInterface, already
 * declared via the engine headers) returns the actual font FILE the layout
 * engine loaded; handing the host that exact file is what makes glyph indices
 * line up exactly (incl. ligatures). */
#define TKREC_AAT_FONT_FLAG  0xFFFFu
#define TKREC_OTGR_FONT_FLAG 0xFFFEu

#ifdef __cplusplus
extern "C" {
#endif

/* Prototypes (also declared at the engine call sites). */
int  tkrec_begin_page(int page_index, int count0, int wsp, int hsp);
int  tkrec_end_page  (int page_index, int count0, int wsp, int hsp);
int  tkrec_emit_glyph(int font_id, int at_size, unsigned glyph_id,
                      int x, int y, int w, int h, int d);
void tkrec_declare_font(int font_id);
void tkrec_emit_native(int node, int x_origin, int y_origin);
void tkrec_emit_rule(int x, int y_bottom, int w, int h);

static void tkrec_fill_page(texkit_page_info *pi, int page_index, int count0,
                            int wsp, int hsp) {
    memset(pi, 0, sizeof *pi);
    pi->page_index  = (uint32_t) page_index;
    pi->tex_count0  = count0;
    pi->page_width  = wsp;
    pi->page_height = hsp;
}

int tkrec_begin_page(int page_index, int count0, int wsp, int hsp) {
    texkit_page_info pi;
    tkrec_fill_page(&pi, page_index, count0, wsp, hsp);
    return (int) texkit_bridge_begin_page(xetex_tls_ctx, &pi);
}

int tkrec_end_page(int page_index, int count0, int wsp, int hsp) {
    texkit_page_info pi;
    tkrec_fill_page(&pi, page_index, count0, wsp, hsp);
    return (int) texkit_bridge_end_page(xetex_tls_ctx, &pi);
}

/* Native (OpenType) glyphs carry real font glyph INDICES; TFM glyphs carry CHAR
 * CODES. The host must render them differently, so the kind is signalled on the
 * node's tag (a clean per-glyph channel until a dedicated ABI field lands). */
#define TKREC_TAG_CHAR   ((texkit_tag) 0x54464d31u)  /* 'TFM1' - char-coded */
#define TKREC_TAG_NATIVE ((texkit_tag) 0x4f544631u)  /* 'OTF1' - glyph indices */

static int tkrec_emit1(int font_id, int at_size, unsigned glyph_id,
                       int x, int y, int w, int h, int d, texkit_tag tag) {
    texkit_draw_node n;
    texkit_glyph g;
    memset(&n, 0, sizeof n);
    memset(&g, 0, sizeof g);
    g.glyph_id = glyph_id;
    g.advance  = (texkit_sp) w;
    n.kind         = TEXKIT_NODE_GLYPH;
    n.x = (texkit_sp) x;  n.y = (texkit_sp) y;
    n.w = (texkit_sp) w;  n.h = (texkit_sp) h;  n.d = (texkit_sp) d;
    n.tag          = tag;
    n.font.font_id = (int32_t) font_id;
    n.font.at_size = (texkit_sp) at_size;
    n.glyphs       = &g;
    n.glyph_count  = 1;
    return (int) texkit_bridge_emit_node(xetex_tls_ctx, &n);
}

int tkrec_emit_glyph(int font_id, int at_size, unsigned glyph_id,
                     int x, int y, int w, int h, int d) {
    return tkrec_emit1(font_id, at_size, glyph_id, x, y, w, h, d, TKREC_TAG_CHAR);
}

/* A rule (fraction bar, radical line, \hrule/\vrule). The DVI set_rule/put_rule
 * reference point is the LOWER-left corner; the rule extends UP by h. We hand
 * the host a RULE node whose (x,y) is the TOP-left and (w,h) the box. */
void tkrec_emit_rule(int x, int y_bottom, int w, int h) {
    texkit_draw_node n;
    memset(&n, 0, sizeof n);
    n.kind = TEXKIT_NODE_RULE;
    n.x = (texkit_sp) x;
    n.y = (texkit_sp)(y_bottom - h);
    n.w = (texkit_sp) w;
    n.h = (texkit_sp) h;
    texkit_bridge_emit_node(xetex_tls_ctx, &n);
}

/* Emit a XeTeX native (OpenType) word/glyph node. The glyph ids here are REAL
 * font glyph indices (post-shaping: ligatures, kerning, math layout), which the
 * host renders directly with QGlyphRun (no char-code mapping). Node layout
 * (XeTeX_ext.c makeXDVGlyphArrayData): mem[node+4].qqqq.b1=native font,
 * .b2=glyph count, mem[node+1].cint=width, mem[node+5].ptr -> FixedPoint
 * locations[count] (x,y, sp) then uint16 glyphIDs[count]. Subtype 42 is a
 * single glyph_node (id in .b2, no array). */
void tkrec_emit_native(int node, int x_origin, int y_origin) {
    xetex_context *ctx = xetex_tls_ctx;
    memoryword *mem;
    int subtype, f, i, count;
    texkit_sp atsize, width;
    if (!ctx) return;
    mem     = ctx->s_zmem;
    subtype = (int) mem[node].hh.b1;
    f       = (int) mem[node + 4].qqqq.b1;
    atsize  = (texkit_sp) ctx->s_fontsize[f];
    width   = (texkit_sp) mem[node + 1].cint;

    if (subtype == 42) {                                /* glyph_node: glyph id = native_length (.b2) */
        unsigned gid = (unsigned) mem[node + 4].qqqq.b2;
        tkrec_emit1(f, atsize, gid, x_origin, y_origin, width, 0, 0, TKREC_TAG_NATIVE);
        return;
    }
    /* native_word (40) / native_word_AT (41): a shaped glyph run. The GLYPH
     * count is .b3 (native_glyph_count); .b2 is native_length, the CHAR count
     * (they differ once shaping collapses chars into ligatures). */
    count = (int) mem[node + 4].qqqq.b3;
    if (count <= 0 || !mem[node + 5].ptr) return;
    {
        const int32_t        *locs = (const int32_t *) mem[node + 5].ptr;   /* x,y pairs */
        const unsigned short *gids = (const unsigned short *) (locs + 2 * (size_t) count);
        for (i = 0; i < count; ++i) {
            texkit_sp gx  = x_origin + (texkit_sp) locs[2 * i];
            texkit_sp gy  = y_origin + (texkit_sp) locs[2 * i + 1];
            texkit_sp adv = (i + 1 < count) ? (texkit_sp)(locs[2 * (i + 1)] - locs[2 * i])
                                            : (width - (texkit_sp) locs[2 * i]);
            tkrec_emit1(f, atsize, gids[i], gx, gy, adv, 0, 0, TKREC_TAG_NATIVE);
        }
    }
}

/* Declare a font the first time it appears at shipout. Extracts the engine's
 * font name from the string pool (narrowing the 16-bit pool units to bytes -
 * classic TFM font names are ASCII) and hands it + the at-size to the seam. */
void tkrec_declare_font(int font_id) {
    xetex_context *ctx = xetex_tls_ctx;
    texkit_font_ref fref;
    char namebuf[1024];
    int  len = 0;
    unsigned area;

    if (!ctx) return;
    area = (unsigned) ctx->s_fontarea[font_id];
    if ((area == TKREC_AAT_FONT_FLAG || area == TKREC_OTGR_FONT_FLAG) &&
        ctx->s_fontlayoutengine[font_id]) {
        /* Native (OpenType/AAT) font: hand the host the EXACT file the engine
         * loaded, so its glyph indices match (incl. ligatures). */
        uint32_t index = 0;
        char *path = getFontFilename((XeTeXLayoutEngine) ctx->s_fontlayoutengine[font_id], &index);
        if (path) {
            int i = 0;
            while (path[i] && len < (int) sizeof(namebuf) - 1) namebuf[len++] = path[i++];
            free(path);
        }
    } else {
        /* TFM font: the pool-stored TFM name (the host substitutes + char-codes). */
        int nm = (int) ctx->s_fontname[font_id];
        if (nm >= 65536) {
            int start = (int) ctx->s_strstart[nm - 65536];
            int end   = (int) ctx->s_strstart[nm - 65536 + 1];
            int i;
            for (i = start; i < end && len < (int) sizeof(namebuf) - 1; ++i)
                namebuf[len++] = (char) ctx->s_strpool[i];
        }
    }
    namebuf[len] = '\0';

    fref.font_id = (int32_t) font_id;
    fref.at_size = (texkit_sp) ctx->s_fontsize[font_id];
    texkit_bridge_declare_font(ctx, &fref, namebuf, (size_t) len);
}

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_ENGINE_REAL */
