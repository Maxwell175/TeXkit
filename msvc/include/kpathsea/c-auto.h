/* MSVC-flavoured kpathsea c-auto.h override (spike): the autotools-generated one
   is configured for MinGW and declares POSIX features MSVC lacks. Shadow it by
   putting this dir first on the include path. */
#ifndef KPATHSEA_C_AUTO_H
#define KPATHSEA_C_AUTO_H

#define KPSEVERSION "kpathsea version 6.4.2"

/* --- features MSVC HAS --- */
#define HAVE_ASSERT_H 1
#define HAVE_DECL_ISASCII 1
#define HAVE_DECL_PUTENV 1
#define HAVE_FLOAT_H 1
#define HAVE_GETCWD 1            /* via _getcwd (kpathsea maps) */
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_MEMCMP 1
#define HAVE_MEMCPY 1
#define HAVE_MKTEMP 1           /* _mktemp */
#define HAVE_PUTENV 1           /* _putenv */
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRCHR 1
#define HAVE_STRING_H 1
#define HAVE_STRRCHR 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_WCHAR_H 1
#define STDC_HEADERS 1

/* --- features MSVC LACKS (left undefined so kpathsea uses its win32 fallbacks) ---
   HAVE_UNISTD_H, HAVE_DIRENT_H, HAVE_SYS_PARAM_H, HAVE_PWD_H, HAVE_STRINGS_H,
   HAVE_FSEEKO, HAVE_MKSTEMP, GETCWD_FORKS, HAVE_NDIR_H, HAVE_SYS_DIR_H,
   HAVE_SYS_NDIR_H, HAVE_DLFCN_H, HAVE_STRUCT_STAT_ST_MTIM, HAVE_MINIX_CONFIG_H */

#define MAKE_TEX_FMT_BY_DEFAULT 0
#define MAKE_TEX_MF_BY_DEFAULT 0
#define MAKE_TEX_PK_BY_DEFAULT 0
#define MAKE_TEX_TEX_BY_DEFAULT 0
#define MAKE_TEX_TFM_BY_DEFAULT 0
#define MAKE_OMEGA_OCP_BY_DEFAULT 0
#define MAKE_OMEGA_OFM_BY_DEFAULT 0

#define KPSE_PACKAGE "kpathsea"
#define KPSE_PACKAGE_BUGREPORT "tex-k@tug.org"
#define KPSE_PACKAGE_NAME "Kpathsea"
#define KPSE_PACKAGE_STRING "Kpathsea 6.4.2"
#define KPSE_PACKAGE_TARNAME "kpathsea"
#define KPSE_PACKAGE_URL ""
#define KPSE_PACKAGE_VERSION "6.4.2"
#define KPSE_VERSION "6.4.2"

#define SIZEOF_LONG 4
#define WRAP_SNPRINTF 1     /* MSVC snprintf is fine on modern UCRT, but keep kpathsea's wrapper off-path */
#define _FILE_OFFSET_BITS 64

#endif /* !KPATHSEA_C_AUTO_H */
