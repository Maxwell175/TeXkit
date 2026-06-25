/* std_font_null.c - Layer-4 font-discovery placeholder.
 *
 * Always reports NOT_FOUND. This is where a real platform resolver
 * (fontconfig on Linux, Core Text on macOS, DirectWrite on Windows) plugs in:
 * it would parse the texkit_font_request, locate a face by name, open the font
 * FILE as a texkit_input_handle, and fill texkit_font_face. Shipping this null
 * version means "no system-font discovery" explicitly (documents do still
 * typeset with fonts supplied through the FILE input seam). */
#include "texkit/texkit_std.h"
#include <string.h>

static texkit_font_status TEXKIT_CALL
resolve(void *userdata, const texkit_font_request *req, texkit_font_face *face) {
    (void)userdata; (void)req; (void)face;
    return TEXKIT_FONT_NOT_FOUND;
}

texkit_font_hooks TEXKIT_CALL texkit_std_font_null(void) {
    texkit_font_hooks f;
    memset(&f, 0, sizeof(f));
    f.struct_size    = sizeof(f);
    f.struct_version = TEXKIT_VERSION;
    f.userdata       = NULL;
    f.resolve        = resolve;
    f.release_face   = NULL;
    return f;
}
