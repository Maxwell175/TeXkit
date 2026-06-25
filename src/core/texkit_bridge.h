#ifndef TEXKIT_BRIDGE_H
#define TEXKIT_BRIDGE_H
/* NON-INSTALLED Layer-3 PRIVATE bridge. The Layer-2 hook site / wrapped lib
 * fn never names TeXkit; it calls these with the live ctx. The bridge
 * recovers the engine via s_host and either dispatches to its seam table or
 * applies the inert default. This is where null-seam-is-inert is encoded. */
#include "texkit_internal.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Wrapped a/b/w_open_in + the output open path. found/accepted on *out keep
 * 'absent, fine' off the status channel. NULL provider => found/accepted=0. */
texkit_status texkit_bridge_input_open(xetex_context *ctx, const char *name,
                                       size_t name_len, texkit_kind kind,
                                       int is_gz, int must_exist,
                                       texkit_open_result *out);
texkit_status texkit_bridge_output_open(xetex_context *ctx, const char *name,
                                        size_t name_len, texkit_kind kind,
                                        int is_primary,
                                        texkit_output_open_result *out);
/* Wrapped print/wterm/wlog. NULL sink => discarded (void: can't fail run). */
void                texkit_bridge_diag(xetex_context *ctx, const texkit_diag *event);
texkit_error_action texkit_bridge_prompt(xetex_context *ctx, const texkit_diag *event);
/* Wrapped \write18 / \input "|cmd". NULL hook => DENIED. */
texkit_status texkit_bridge_shell(xetex_context *ctx, texkit_shell_kind kind,
                                  const char *cmd, size_t cmd_len,
                                  texkit_shell_result *out,
                                  texkit_input_handle **pipe_out,
                                  const texkit_input_vtable **pipe_vtable);
/* Wrapped XeTeXFontMgr by-name lookup. NULL hook => NOT_FOUND. */
texkit_font_status texkit_bridge_font(xetex_context *ctx,
                                      const texkit_font_request *req,
                                      texkit_font_face *face);
/* Called from texkit-rec.ch in hlist/vlist_out. NULL draw seam => inert. */
texkit_draw_flow texkit_bridge_begin_page(xetex_context *ctx, const texkit_page_info *p);
texkit_draw_flow texkit_bridge_emit_node(xetex_context *ctx, const texkit_draw_node *n);
texkit_draw_flow texkit_bridge_end_page(xetex_context *ctx, const texkit_page_info *p);
/* First appearance of a font_id in node payloads. NULL draw seam => inert. */
void             texkit_bridge_declare_font(xetex_context *ctx,
                                            const texkit_font_ref *font,
                                            const char *ps_name, size_t ps_len);
/* Called from texkit-prim.ch main_control. NULL/unknown => undefined. */
texkit_status    texkit_bridge_command(xetex_context *ctx, texkit_command_id id,
                                       texkit_cmd_context *cc);

/* ---- Reference inlines: s_host->seam dispatch + inert-default, concrete ---*/
static inline texkit_draw_flow
texkit_bridge_emit_node_impl(xetex_context *ctx, const texkit_draw_node *n) {
    texkit_engine *e = texkit_engine_of(ctx);          /* s_host recovery */
    if (!e || !e->have.draw || !e->draw.emit_node) return TEXKIT_DRAW_CONTINUE; /* inert */
    return e->draw.emit_node(e->draw.userdata, n);     /* dispatch to seam table */
}
static inline texkit_status
texkit_bridge_shell_impl(xetex_context *ctx, texkit_shell_kind kind,
                         const char *cmd, size_t cmd_len,
                         texkit_shell_result *out,
                         texkit_input_handle **pipe_out,
                         const texkit_input_vtable **pipe_vtable) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.shell || !e->shell.authorize) return TEXKIT_DENIED; /* denied */
    if (e->shell.authorize(e->shell.userdata, kind, cmd, cmd_len) != TEXKIT_SHELL_ALLOW)
        return TEXKIT_DENIED;
    if (!e->shell.execute) {                 /* authorized but no runner: dry-run */
        if (out) { out->ran = 0; out->exit_code = 0; }
        return TEXKIT_OK;
    }
    return e->shell.execute(e->shell.userdata, kind, cmd, cmd_len,
                            out, pipe_out, pipe_vtable);
}

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_BRIDGE_H */
