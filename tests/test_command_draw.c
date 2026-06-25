/* test_command_draw.c - WHITE-BOX test of the bridge + the in-handler command
 * API, driving the command seam through the internal bridge directly. Asserts:
 *   - a custom command stamps the current tag-in-force (TEXKIT_CUR_TAG);
 *   - that tag reads back through the in-handler API (texkit_cmd_get_tag);
 *   - s_host recovery (texkit_engine_of) returns the owning engine;
 *   - every NULL seam is inert (shell DENIED, font NOT_FOUND, draw CONTINUE,
 *     input miss) rather than a crash;
 *   - an unregistered command id is "undefined" (NOT_FOUND);
 *   - a real shipout job drives the draw seam and emits at least one node.
 * The tag is NOT asserted on a draw node: provenance-on-node is not implemented
 * (the shim parks a native/char sentinel in node.tag).
 * Links texkit-std and includes the private headers (-Isrc/core + engine inc). */
#include "texkit/texkit_engine.h"
#include "texkit_internal.h"   /* texkit_engine, texkit_engine_of, TEXKIT_CUR_TAG */
#include "texkit_bridge.h"     /* texkit_bridge_* entry points */
#include "test_util.h"
#include <string.h>

static int g_nodes = 0;

static texkit_draw_flow TEXKIT_CALL cap_emit(void *u, const texkit_draw_node *n) {
    (void)u; (void)n;
    ++g_nodes;
    return TEXKIT_DRAW_CONTINUE;
}

/* a custom command that stamps (tag=4242, tag_id=7) into the context */
static texkit_status TEXKIT_CALL anchor_cmd(void *userdata, texkit_command_id id,
                                            texkit_cmd_context *cc) {
    (void)userdata; (void)id;
    return texkit_cmd_set_tag(cc, 4242, 7);
}

int main(void) {
    texkit_config cfg;
    texkit_draw_hooks draw;
    texkit_command_def def;
    texkit_command_registry reg;
    texkit_command_id id = TEXKIT_COMMAND_NONE;
    texkit_engine *e;

    texkit_std_mem *mem;
    texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_PAGE);

    TEXKIT_INIT_STRUCT(cfg);
    TEXKIT_INIT_STRUCT(draw);
    draw.emit_node = cap_emit;
    cfg.draw = &draw;
    cfg.io = &io;                          /* JOB_PAGE ships a rule node */

    memset(&def, 0, sizeof(def));
    def.name = "texkitanchor"; def.name_len = 12; def.fn = anchor_cmd;
    TEXKIT_INIT_STRUCT(reg);
    reg.commands = &def; reg.command_count = 1;
    cfg.commands = &reg;

    e = texkit_create(&cfg, NULL);
    CHECK(e != NULL);
    if (!e) { texkit_std_mem_free(mem); return TEST_REPORT("command_draw"); }

    /* the registry assigned the first id (1) */
    CHECK_EQ_INT(e->command_count, 1);
    id = e->commands[0].id;
    CHECK(id != TEXKIT_COMMAND_NONE);

    /* s_host recovery */
    CHECK(texkit_engine_of(&e->ctx) == e);

    /* ---- fire the command through the bridge (as a hook site would) ---- */
    {
        texkit_cmd_context cc;
        cc.engine = e;
        xetex_tls_ctx = &e->ctx;                 /* install (run protocol) */
        CHECK_EQ_INT(texkit_bridge_command(&e->ctx, id, &cc), TEXKIT_OK);
        /* the tag-in-force is now stamped (parked on the engine struct) */
        CHECK_EQ_INT(TEXKIT_CUR_TAG(e), 4242);
        CHECK_EQ_INT(TEXKIT_CUR_TAG_ID(e), 7);
        {   /* read it back through the in-handler API */
            texkit_tag t = 0; uint32_t tid = 0;
            CHECK_EQ_INT(texkit_cmd_get_tag(&cc, &t, &tid), TEXKIT_OK);
            CHECK_EQ_INT(t, 4242);
            CHECK_EQ_INT(tid, 7);
        }
        /* unknown command id => undefined */
        CHECK_EQ_INT(texkit_bridge_command(&e->ctx, 999999u, &cc), TEXKIT_NOT_FOUND);
        xetex_tls_ctx = NULL;                    /* uninstall */
    }

    /* ---- run a real shipout job: the draw seam fires and emits the rule node.
     * (We do NOT assert the command's tag on the node: provenance-on-node is
     * unimplemented in the real engine.) ---- */
    {
        texkit_run_options opt;
        texkit_test_opts(&opt);
        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);
        CHECK(g_nodes >= 1);                     /* the shipped rule node */
    }

    texkit_destroy(e);
    texkit_std_mem_free(mem);

    /* ---- null-is-inert defaults via the bridge on a bare engine ---- */
    {
        texkit_config bare;
        texkit_engine *b;
        texkit_open_result oo;
        texkit_shell_result sr;
        texkit_input_handle *pipe = NULL;
        const texkit_input_vtable *pv = NULL;
        texkit_font_request req;
        texkit_font_face face;
        texkit_page_info page;
        texkit_draw_node node;

        TEXKIT_INIT_STRUCT(bare);
        b = texkit_create(&bare, NULL);
        CHECK(b != NULL);
        xetex_tls_ctx = &b->ctx;

        memset(&oo, 0, sizeof(oo));
        CHECK_EQ_INT(texkit_bridge_input_open(&b->ctx, "x.tex", 5, TEXKIT_KIND_TEX,
                                              0, 1, &oo), TEXKIT_OK);
        CHECK_EQ_INT(oo.found, 0);               /* unset input => miss, fine */

        CHECK_EQ_INT(texkit_bridge_shell(&b->ctx, TEXKIT_SHELL_WRITE18, "ls", 2,
                                         &sr, &pipe, &pv), TEXKIT_DENIED);

        memset(&req, 0, sizeof(req)); memset(&face, 0, sizeof(face));
        req.name = "Times"; req.name_len = 5;
        CHECK_EQ_INT(texkit_bridge_font(&b->ctx, &req, &face), TEXKIT_FONT_NOT_FOUND);

        memset(&page, 0, sizeof(page));
        memset(&node, 0, sizeof(node));
        CHECK_EQ_INT(texkit_bridge_begin_page(&b->ctx, &page), TEXKIT_DRAW_CONTINUE);
        CHECK_EQ_INT(texkit_bridge_emit_node(&b->ctx, &node), TEXKIT_DRAW_CONTINUE);

        xetex_tls_ctx = NULL;
        texkit_destroy(b);
    }

    return TEST_REPORT("command_draw");
}
