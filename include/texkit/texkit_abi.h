#ifndef TEXKIT_ABI_H
#define TEXKIT_ABI_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* --- Export / visibility / calling convention -------------------------
 * Build the shared library with TEXKIT_BUILD to export; consumers leave it
 * undefined to import. TEXKIT_STATIC = undecorated static build. TEXKIT_CALL
 * is explicit so the boundary is convention-stable regardless of a host
 * compiler's default, and is applied to EVERY seam fnptr via TEXKIT_FNPTR. */
#if defined(_WIN32) || defined(__CYGWIN__)
#  define TEXKIT_CALL __cdecl
#  if defined(TEXKIT_STATIC)
#    define TEXKIT_API
#  elif defined(TEXKIT_BUILD)
#    define TEXKIT_API __declspec(dllexport)
#  else
#    define TEXKIT_API __declspec(dllimport)
#  endif
#else
#  define TEXKIT_CALL
#  if defined(TEXKIT_STATIC)
#    define TEXKIT_API
#  elif defined(TEXKIT_BUILD) && (defined(__GNUC__) || defined(__clang__))
#    define TEXKIT_API __attribute__((visibility("default")))
#  else
#    define TEXKIT_API
#  endif
#endif

/* Declare a calling-convention-correct function pointer for a seam table. */
#define TEXKIT_FNPTR(ret, name, params) ret(TEXKIT_CALL *name) params

/* Thread-local keyword that compiles in BOTH C11 and C++ (a bare
 * _Thread_local fails as C++). */
#if defined(__cplusplus)
#  define TEXKIT_THREAD_LOCAL thread_local
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#  define TEXKIT_THREAD_LOCAL _Thread_local
#else
#  define TEXKIT_THREAD_LOCAL
#endif

/* --- Versioning -------------------------------------------------------
 * MAJOR breaks binary contract; MINOR appends fields/enumerators/functions
 * (old binaries keep working); PATCH is bugfix-only. */
#define TEXKIT_VERSION_MAJOR 0
#define TEXKIT_VERSION_MINOR 1
#define TEXKIT_VERSION_PATCH 0
#define TEXKIT_VERSION_ENCODE(maj, min, pat) \
    (((uint32_t)(maj) << 24) | ((uint32_t)(min) << 16) | ((uint32_t)(pat) << 8))
#define TEXKIT_VERSION \
    TEXKIT_VERSION_ENCODE(TEXKIT_VERSION_MAJOR, TEXKIT_VERSION_MINOR, TEXKIT_VERSION_PATCH)

/* --- Struct extensibility --------------------------------------------
 * Every versioned host/library-exchanged struct opens with these two fields
 * BY VALUE. The library reads min(caller struct_size, its own sizeof), so a
 * newer caller's trailing fields are ignored and an older caller is
 * zero-extended -> a TeX Live bump / Layer-4 growth adds trailing seam
 * fields without a MAJOR bump. Direction-aware: a config's struct_size
 * reflects the CALLER's build; an error's reflects the LIBRARY's build. */
typedef struct texkit_struct_header {
    size_t   struct_size;     /* sizeof(T) as the producer compiled it      */
    uint32_t struct_version;  /* TEXKIT_VERSION the producer compiled against*/
} texkit_struct_header;

/* Zero a versioned struct and stamp size+version. Requires <string.h> for
 * memset at the call site. Works on texkit_config and every seam table. */
#define TEXKIT_INIT_STRUCT(obj)                  \
    do {                                         \
        memset(&(obj), 0, sizeof(obj));          \
        (obj).struct_size = sizeof(obj);         \
        (obj).struct_version = TEXKIT_VERSION;   \
    } while (0)

/* --- Fundamental opaque handle ---------------------------------------
 * One per instance; wholly opaque (defined only in the private
 * texkit_internal.h). The Layer-1 xetex_context it owns is never exposed. */
typedef struct texkit_engine texkit_engine;

/* Non-owning counted byte view (logical names, message bodies). NOT
 * NUL-terminated in general; len is authoritative; data may be NULL iff
 * len==0. (No compound-literal helper macro is provided in the public
 * header: a compound literal is a GNU extension under ISO C++.) */
typedef struct texkit_bytes {
    const unsigned char *data;
    size_t               len;
} texkit_bytes;

/* Byte offset / length. -1 == unknown / not applicable (a streaming input
 * whose length the host cannot cheaply determine). Signed 64-bit: aux
 * structures can exceed 2 GiB. */
typedef int64_t texkit_off;

/* TeX scaled point: 1pt = 65536sp. Draw coordinates are absolute
 * device-frame sp, origin page top-left, x right, y down. */
typedef int32_t texkit_sp;
#define TEXKIT_SP_PER_PT 65536

/* Semantic provenance token that rides a node from its creation site through
 * shipout to texkit_draw_node.tag, enabling output-region -> source-command
 * mapping. 0 == TEXKIT_TAG_NONE. */
typedef uint32_t texkit_tag;
#define TEXKIT_TAG_NONE ((texkit_tag)0)

/* Opaque host-owned byte-handle TOKENS. The engine never dereferences them;
 * it passes them back to the vtable that minted them. The input handle type
 * is shared by the file-input seam, the font-discovery seam, and the
 * shell pipe-in path so there is ONE byte-reader path in the engine. */
typedef struct texkit_input_handle  texkit_input_handle;
typedef struct texkit_output_handle texkit_output_handle;

/* Whence for the input seek op; int32-pinned. */
typedef enum texkit_seek {
    TEXKIT_SEEK_SET = 0,
    TEXKIT_SEEK_CUR = 1,
    TEXKIT_SEEK_END = 2,
    TEXKIT_SEEK_FORCE_INT32 = 0x7fffffff
} texkit_seek;

/* Resource KIND (Tectonic TTBC_FILE_FORMAT analogue). The engine hands the
 * host (logical name, kind), never a path: a disk host maps kind->search
 * path+extension, an in-memory sandbox maps (kind,name)->a buffer, a cache
 * maps it->a digest. No path syntax implied. int32-pinned. */
typedef enum texkit_kind {
    TEXKIT_KIND_TEX = 0,
    TEXKIT_KIND_FORMAT = 1,
    TEXKIT_KIND_TFM = 2,
    TEXKIT_KIND_OFM = 3,
    TEXKIT_KIND_ENCODING = 4,
    TEXKIT_KIND_FONT_FILE = 5,
    TEXKIT_KIND_VF = 6,
    TEXKIT_KIND_MAP = 7,
    TEXKIT_KIND_CMAP = 8,
    TEXKIT_KIND_BIB = 9,
    TEXKIT_KIND_BST = 10,
    TEXKIT_KIND_CNF = 11,
    TEXKIT_KIND_PROGRAM_DATA = 12,
    /* Text-output channels for the host output seam (see texkit_io.h). The
     * engine's transcript, \write streams, and terminal are byte-funneled
     * (no FILE* ever touches disk when the host accepts them). Additive /
     * minor-version-safe; values stay within a byte (OTHER=255 is the
     * catch-all sentinel and must remain highest of the named kinds). */
    TEXKIT_KIND_LOG = 13,          /* the .log transcript file */
    TEXKIT_KIND_WRITE_STREAM = 14, /* \openout / \write[0..15] streams */
    TEXKIT_KIND_TERMINAL = 15,     /* console/diagnostic output (stdout) */
    TEXKIT_KIND_OTHER = 255,
    TEXKIT_KIND_FORCE_INT32 = 0x7fffffff
} texkit_kind;

#ifdef __cplusplus
}
#endif
#endif /* TEXKIT_ABI_H */
