/* texkit_abi.c - runtime ABI version negotiation. Pure; callable any thread. */
#include "texkit/texkit_engine.h"

uint32_t TEXKIT_CALL texkit_abi_version(void) {
    return TEXKIT_VERSION;
}

texkit_status TEXKIT_CALL texkit_abi_check(uint32_t caller_version) {
    /* Same MAJOR, and library MINOR >= caller MINOR (the library can serve an
     * older caller; a newer caller may need fields this library lacks). */
    uint32_t lib_major    = (TEXKIT_VERSION >> 24) & 0xffu;
    uint32_t caller_major = (caller_version >> 24) & 0xffu;
    uint32_t lib_minor    = (TEXKIT_VERSION >> 16) & 0xffu;
    uint32_t caller_minor = (caller_version >> 16) & 0xffu;
    if (lib_major != caller_major) return TEXKIT_ERR_ABI_VERSION;
    if (lib_minor < caller_minor)  return TEXKIT_ERR_ABI_VERSION;
    return TEXKIT_OK;
}
