/* texkit_status.c - the two-channel error model's pure/library side: family
 * predicates, the stable status-name table, and texkit_error_free. */
#include "texkit/texkit_status.h"
#include <stdlib.h>

int TEXKIT_CALL texkit_status_is_ok(texkit_status s) {
    return s == TEXKIT_OK;
}
int TEXKIT_CALL texkit_status_is_control(texkit_status s) {
    return (int)s >= 1 && (int)s <= 99;
}
int TEXKIT_CALL texkit_status_is_error(texkit_status s) {
    return (int)s >= 100;
}

const char *TEXKIT_CALL texkit_status_name(texkit_status s) {
    switch (s) {
    case TEXKIT_OK:                  return "TEXKIT_OK";
    case TEXKIT_NOT_FOUND:           return "TEXKIT_NOT_FOUND";
    case TEXKIT_END_OF_INPUT:        return "TEXKIT_END_OF_INPUT";
    case TEXKIT_DENIED:              return "TEXKIT_DENIED";
    case TEXKIT_ABORTED:             return "TEXKIT_ABORTED";
    case TEXKIT_ERR_INVALID_ARGUMENT:return "TEXKIT_ERR_INVALID_ARGUMENT";
    case TEXKIT_ERR_INVALID_HANDLE:  return "TEXKIT_ERR_INVALID_HANDLE";
    case TEXKIT_ERR_ABI_VERSION:     return "TEXKIT_ERR_ABI_VERSION";
    case TEXKIT_ERR_UNSUPPORTED:     return "TEXKIT_ERR_UNSUPPORTED";
    case TEXKIT_ERR_INVALID_STATE:   return "TEXKIT_ERR_INVALID_STATE";
    case TEXKIT_ERR_BUSY:            return "TEXKIT_ERR_BUSY";
    case TEXKIT_ERR_IO:              return "TEXKIT_ERR_IO";
    case TEXKIT_ERR_INPUT:           return "TEXKIT_ERR_INPUT";
    case TEXKIT_ERR_OUTPUT:          return "TEXKIT_ERR_OUTPUT";
    case TEXKIT_ERR_FONT:            return "TEXKIT_ERR_FONT";
    case TEXKIT_ERR_SHELL:           return "TEXKIT_ERR_SHELL";
    case TEXKIT_ERR_FORMAT:          return "TEXKIT_ERR_FORMAT";
    case TEXKIT_ERR_HOST:            return "TEXKIT_ERR_HOST";
    case TEXKIT_ERR_ENGINE:          return "TEXKIT_ERR_ENGINE";
    case TEXKIT_ERR_TEX_FATAL:       return "TEXKIT_ERR_TEX_FATAL";
    case TEXKIT_ERR_TEX_SYNTAX:      return "TEXKIT_ERR_TEX_SYNTAX";
    case TEXKIT_ERR_INTERRUPTED:     return "TEXKIT_ERR_INTERRUPTED";
    case TEXKIT_ERR_OUT_OF_MEMORY:   return "TEXKIT_ERR_OUT_OF_MEMORY";
    case TEXKIT_ERR_CAPACITY:        return "TEXKIT_ERR_CAPACITY";
    case TEXKIT_ERR_INTERNAL:        return "TEXKIT_ERR_INTERNAL";
    case TEXKIT_ERR_UNKNOWN:         return "TEXKIT_ERR_UNKNOWN";
    case TEXKIT_STATUS_FORCE_INT32:  break; /* not a real code */
    }
    return "TEXKIT_ERR_UNKNOWN";
}

/* Free a create-time error (no owning engine). Errors from
 * texkit_engine_last_error are engine-owned and must NOT be passed here; this
 * function only releases blocks minted by texkit_create's failure path, which
 * are allocated as a single block (struct + message) via malloc. */
void TEXKIT_CALL texkit_error_free(const texkit_error *err) {
    /* The create-time error and its message are co-allocated in one malloc
     * block whose address is the struct itself (see texkit_engine.c
     * make_create_error), so a single free suffices. const is shed
     * deliberately: ownership transferred to the caller at the API boundary. */
    free((void *)(uintptr_t)err);
}
