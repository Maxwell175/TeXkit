/* texkit_command.c - the in-handler API (seam #7's engine touch-points). A
 * command handler receives an opaque texkit_cmd_context; these are the ONLY
 * operations it may perform on the live engine. They never expose
 * xetex_context. Frozen surface: set_tag/get_tag/emit_marker/scan_int.
 *
 * The "current tag in force" is stored on the engine (TEXKIT_CUR_TAG): set_tag
 * records it, get_tag reads it back. scan_int needs a live TeX scanner, which is
 * not wired through this API yet, so it reports TEXKIT_ERR_INVALID_STATE per its
 * contract. */
#include "texkit_internal.h"

texkit_status TEXKIT_CALL
texkit_cmd_set_tag(texkit_cmd_context *cc, texkit_tag tag, uint32_t tag_id) {
    if (!cc || !cc->engine) return TEXKIT_ERR_INVALID_HANDLE;
    TEXKIT_CUR_TAG(cc->engine) = tag;
    TEXKIT_CUR_TAG_ID(cc->engine) = tag_id;
    return TEXKIT_OK;
}

texkit_status TEXKIT_CALL
texkit_cmd_get_tag(texkit_cmd_context *cc, texkit_tag *tag, uint32_t *tag_id) {
    if (!cc || !cc->engine) return TEXKIT_ERR_INVALID_HANDLE;
    if (tag)    *tag    = TEXKIT_CUR_TAG(cc->engine);
    if (tag_id) *tag_id = TEXKIT_CUR_TAG_ID(cc->engine);
    return TEXKIT_OK;
}

texkit_status TEXKIT_CALL
texkit_cmd_emit_marker(texkit_cmd_context *cc, texkit_tag tag, uint32_t tag_id) {
    if (!cc || !cc->engine) return TEXKIT_ERR_INVALID_HANDLE;
    /* Records (tag, tag_id) as the current tag-in-force; a subsequent shipped
     * node carries it. (Appending a dedicated zero-dimension marker whatsit at
     * the current list position is not wired through this API yet.) */
    TEXKIT_CUR_TAG(cc->engine) = tag;
    TEXKIT_CUR_TAG_ID(cc->engine) = tag_id;
    return TEXKIT_OK;
}

texkit_status TEXKIT_CALL
texkit_cmd_scan_int(texkit_cmd_context *cc, int32_t *out) {
    if (!cc || !cc->engine) return TEXKIT_ERR_INVALID_HANDLE;
    (void)out;
    /* Not wired to the engine's live scan_int yet. */
    return TEXKIT_ERR_INVALID_STATE;
}
