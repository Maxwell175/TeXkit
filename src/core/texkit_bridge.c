/* texkit_bridge.c - out-of-line bridge entry points the Layer-2 .ch hook
 * sites and wrapped lib functions call with the live xetex_context*. Each one
 * recovers the owning engine via s_host (texkit_engine_of) and either
 * dispatches to its seam table or applies the documented INERT default. This
 * file is the single home of the null-seam-is-inert contract; the engine and
 * the hook sites never null-check a callback.
 *
 * The header ships two reference INLINES (emit_node, shell) showing the
 * pattern; these out-of-line definitions are what actually link, and they
 * implement every seam identically. */
#include "texkit_bridge.h"

/* ---- Seam #1/#2: input / output open ---- */

texkit_status texkit_bridge_input_open(xetex_context *ctx, const char *name,
                                       size_t name_len, texkit_kind kind,
                                       int is_gz, int must_exist,
                                       texkit_open_result *out) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (out) {
        out->found = 0; out->handle = NULL; out->vtable = NULL;
        out->size_hint = -1; out->resolved_name = NULL; out->resolved_name_len = 0;
    }
    if (!e || !e->have.io || !e->io.input_open)
        return TEXKIT_OK;  /* inert: every lookup misses (found stays 0) */
    return e->io.input_open(e->io.userdata, name, name_len, kind,
                            is_gz, must_exist, out);
}

texkit_status texkit_bridge_output_open(xetex_context *ctx, const char *name,
                                        size_t name_len, texkit_kind kind,
                                        int is_primary,
                                        texkit_output_open_result *out) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (out) { out->accepted = 0; out->handle = NULL; out->vtable = NULL; }
    if (!e || !e->have.io || !e->io.output_open)
        return TEXKIT_OK;  /* inert: writes discarded (accepted stays 0) */
    return e->io.output_open(e->io.userdata, name, name_len, kind, is_primary, out);
}

/* ---- Seam #3: terminal / log ---- */

void texkit_bridge_diag(xetex_context *ctx, const texkit_diag *event) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.log || !e->log.emit) return; /* inert: narration discarded */
    e->log.emit(e->log.userdata, event);
}

texkit_error_action texkit_bridge_prompt(xetex_context *ctx,
                                         const texkit_diag *event) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.log || !e->log.prompt)
        return TEXKIT_ERR_ACTION_CONTINUE; /* inert: auto-continue, no tty */
    return e->log.prompt(e->log.userdata, event);
}

/* ---- Seam #4: shell-escape ---- */

texkit_status texkit_bridge_shell(xetex_context *ctx, texkit_shell_kind kind,
                                  const char *cmd, size_t cmd_len,
                                  texkit_shell_result *out,
                                  texkit_input_handle **pipe_out,
                                  const texkit_input_vtable **pipe_vtable) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (out) { out->ran = 0; out->exit_code = 0; }
    if (pipe_out) *pipe_out = NULL;
    if (pipe_vtable) *pipe_vtable = NULL;
    if (!e || !e->have.shell || !e->shell.authorize)
        return TEXKIT_DENIED;  /* inert sandbox default: shell-escape off */
    if (e->shell.authorize(e->shell.userdata, kind, cmd, cmd_len) != TEXKIT_SHELL_ALLOW)
        return TEXKIT_DENIED;
    if (!e->shell.execute)
        return TEXKIT_OK;      /* authorized but no runner: dry-run success */
    return e->shell.execute(e->shell.userdata, kind, cmd, cmd_len,
                            out, pipe_out, pipe_vtable);
}

/* ---- Seam #5: font discovery ---- */

texkit_font_status texkit_bridge_font(xetex_context *ctx,
                                      const texkit_font_request *req,
                                      texkit_font_face *face) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.font || !e->font.resolve)
        return TEXKIT_FONT_NOT_FOUND; /* inert: no system fonts discoverable */
    return e->font.resolve(e->font.userdata, req, face);
}

/* ---- Seam #6: draw / shipout ---- */

texkit_draw_flow texkit_bridge_begin_page(xetex_context *ctx,
                                          const texkit_page_info *p) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.draw || !e->draw.begin_page) return TEXKIT_DRAW_CONTINUE;
    return e->draw.begin_page(e->draw.userdata, p);
}

texkit_draw_flow texkit_bridge_emit_node(xetex_context *ctx,
                                         const texkit_draw_node *n) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.draw || !e->draw.emit_node) return TEXKIT_DRAW_CONTINUE;
    return e->draw.emit_node(e->draw.userdata, n);
}

texkit_draw_flow texkit_bridge_end_page(xetex_context *ctx,
                                        const texkit_page_info *p) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.draw || !e->draw.end_page) return TEXKIT_DRAW_CONTINUE;
    return e->draw.end_page(e->draw.userdata, p);
}

void texkit_bridge_declare_font(xetex_context *ctx, const texkit_font_ref *font,
                                const char *ps_name, size_t ps_len) {
    texkit_engine *e = texkit_engine_of(ctx);
    if (!e || !e->have.draw || !e->draw.declare_font) return;
    e->draw.declare_font(e->draw.userdata, font, ps_name, ps_len);
}

/* ---- Seam #7: command dispatch ---- */

texkit_status texkit_bridge_command(xetex_context *ctx, texkit_command_id id,
                                    texkit_cmd_context *cc) {
    texkit_engine *e = texkit_engine_of(ctx);
    size_t i;
    if (!e) return TEXKIT_NOT_FOUND;
    for (i = 0; i < e->command_count; ++i) {
        if (e->commands[i].id == id) {
            texkit_command_fn fn = e->commands[i].fn;
            if (!fn) return TEXKIT_NOT_FOUND; /* defensive: never registered NULL */
            return fn(e->commands[i].userdata, id, cc);
        }
    }
    return TEXKIT_NOT_FOUND; /* unregistered id => undefined primitive */
}
