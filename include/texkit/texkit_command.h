#ifndef TEXKIT_COMMAND_H
#define TEXKIT_COMMAND_H
#include "texkit_abi.h"
#include "texkit_status.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t texkit_command_id;
#define TEXKIT_COMMAND_NONE ((texkit_command_id)0)

/* Opaque per-invocation context: scopes the limited, safe operations a
 * handler may perform on the live engine during main_control WITHOUT
 * exposing xetex_context. Valid only for the duration of the handler call. */
typedef struct texkit_cmd_context texkit_cmd_context;

/* A command handler. Invoked when the registered primitive's control
 * sequence is expanded. userdata is the registration value; id is the
 * command's assigned id; cc is the live invocation context. Return TEXKIT_OK
 * to continue, or an error to raise a TeX error at the call site. */
typedef texkit_status (TEXKIT_CALL *texkit_command_fn)(
    void *userdata, texkit_command_id id, texkit_cmd_context *cc);

/* One primitive registration. name is the control-sequence spelling WITHOUT
 * the leading backslash (e.g. "texkitanchor"; length supplied); the engine
 * copies it. fn must be non-NULL - a NULL fn is rejected with
 * TEXKIT_ERR_INVALID_ARGUMENT, whereas an UNREGISTERED name is simply an
 * undefined control sequence (the inert default). */
typedef struct texkit_command_def {
    const char       *name;
    size_t            name_len;
    texkit_command_fn fn;
    void             *userdata;
} texkit_command_def;

/* Initial registry passed in texkit_config, size-versioned. NULL/empty =>
 * no custom primitives (inert). */
typedef struct texkit_command_registry {
    size_t   struct_size;
    uint32_t struct_version;
    const texkit_command_def *commands;
    size_t                    command_count;
} texkit_command_registry;

/* ---- The in-handler API (the ONLY engine touch-points a command gets) ----
 * These are the frozen surface a maintainer keeps stable forever. Set/get
 * tag is the must-have region->source mechanism: the handler stamps the
 * 'current tag+id in force', subsequent node creations inherit it, and it
 * arrives on texkit_draw_node.tag/tag_id at shipout. emit_marker and
 * scan_int are the deliberately small expansion set. */

/* Set the current semantic tag+id in force. Every node created after this
 * (until changed again) carries (tag, tag_id). */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_cmd_set_tag(texkit_cmd_context *cc, texkit_tag tag, uint32_t tag_id);
/* Read the current tag+id (for a handler that pushes/pops). */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_cmd_get_tag(texkit_cmd_context *cc, texkit_tag *tag, uint32_t *tag_id);
/* Append a zero-dimension marker whatsit carrying (tag, tag_id) at the
 * current list position, so an exact POINT (not a span) is recoverable at
 * shipout (surfaces as a TEXKIT_NODE_OTHER node with that tag). */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_cmd_emit_marker(texkit_cmd_context *cc, texkit_tag tag, uint32_t tag_id);
/* Scan one integer argument following the primitive (wraps TeX's scan_int),
 * e.g. so \texkitanchor<number> reads its id. Returns
 * TEXKIT_ERR_INVALID_STATE if no integer is present. */
TEXKIT_API texkit_status TEXKIT_CALL
texkit_cmd_scan_int(texkit_cmd_context *cc, int32_t *out);

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_COMMAND_H */
