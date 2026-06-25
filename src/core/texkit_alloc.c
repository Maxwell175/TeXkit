/* texkit_alloc.c - internal allocation + rich-error helpers. Every owned heap
 * block routes through here so the allocator seam (if any) sees it. No globals;
 * the allocator table lives on the engine. */
#include "texkit_internal.h"
#include <stdlib.h>
#include <string.h>

/* The allocator seam is usable only when BOTH alloc AND free are present, so
 * the allocate-side and free-side decisions are ALWAYS identical and a block is
 * never released by a different allocator than created it. A table with alloc
 * but no free is treated as absent here (falls back to libc for both). realloc
 * stays optional and is emulated below. This single predicate is the fix for
 * the alloc/free-asymmetry hazard. */
static int uses_seam(texkit_engine *e) {
    return e && e->have.allocator && e->allocator.alloc && e->allocator.free;
}

void *texkit_alloc(texkit_engine *e, size_t n) {
    if (uses_seam(e)) return e->allocator.alloc(e->allocator.userdata, n);
    return malloc(n);
}

/* Resize p (old_size bytes) to new_size. With no host realloc we emulate with
 * alloc + copy + free, copying only min(old_size,new_size) so the source (the
 * old, possibly-smaller block) is never over-read. free is guaranteed present
 * by uses_seam. The libc path ignores old_size (realloc knows the size). */
void *texkit_realloc(texkit_engine *e, void *p, size_t old_size, size_t new_size) {
    if (uses_seam(e)) {
        if (e->allocator.realloc)
            return e->allocator.realloc(e->allocator.userdata, p, new_size);
        {
            void *np = e->allocator.alloc(e->allocator.userdata, new_size);
            if (!np) return NULL;
            if (p) {
                size_t copy = old_size < new_size ? old_size : new_size;
                if (copy) memcpy(np, p, copy);
                e->allocator.free(e->allocator.userdata, p);
            }
            return np;
        }
    }
    return realloc(p, new_size);
}

void texkit_free(texkit_engine *e, void *p) {
    if (!p) return;
    if (uses_seam(e)) { e->allocator.free(e->allocator.userdata, p); return; }
    free(p);
}

void texkit_clear_error(texkit_engine *e) {
    if (e && e->last_error) {
        texkit_free(e, (void *)(uintptr_t)e->last_error);
        e->last_error = NULL;
    }
}

texkit_status texkit_set_error(texkit_engine *e, texkit_status status,
                               texkit_seam seam, const char *message) {
    size_t mlen;
    texkit_error *err;
    char *msgcopy;
    if (!e) return status;
    texkit_clear_error(e);
    if (!message) message = texkit_status_name(status);
    mlen = strlen(message);
    /* Co-allocate struct + message so last_error is one block. */
    err = (texkit_error *)texkit_alloc(e, sizeof(texkit_error) + mlen + 1);
    if (!err) return status; /* error reporting must never itself fail the API */
    memset(err, 0, sizeof(*err));
    msgcopy = (char *)(err + 1);
    memcpy(msgcopy, message, mlen + 1);
    err->struct_size      = sizeof(texkit_error);
    err->struct_version   = TEXKIT_VERSION;
    err->status           = status;
    err->seam             = seam;
    err->message          = msgcopy;
    err->host_code        = 0;
    err->host_code_domain = 0;
    err->resource.data    = NULL;
    err->resource.len     = 0;
    err->tex_line         = 0;
    e->last_error = err;
    return status;
}
