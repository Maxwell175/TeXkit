/* TeXkit MSVC shim: force-included (/FI) when compiling the engine with MSVC.
   Neutralizes GCC-isms and maps POSIX names the engine uses to their MSVC
   spellings. Empty on non-MSVC. */
#ifndef TK_MSVC_SHIM_H
#define TK_MSVC_SHIM_H
#ifdef _MSC_VER

/* GCC function/var attributes -> nothing. */
#ifndef __attribute__
#  define __attribute__(x)
#endif
#ifndef __extension__
#  define __extension__
#endif

/* POSIX names MSVC spells with a leading underscore. */
#include <string.h>
#ifndef strdup
#  define strdup _strdup
#endif

/* POSIX reentrant time -> the Windows secure variants (already thread-safe,
   reversed arg order). The de-globalized get_date_and_time() uses these. */
#include <time.h>
static __inline struct tm *tk_localtime_r(const time_t *t, struct tm *r) {
  return localtime_s(r, t) == 0 ? r : (struct tm *)0;
}
static __inline struct tm *tk_gmtime_r(const time_t *t, struct tm *r) {
  return gmtime_s(r, t) == 0 ? r : (struct tm *)0;
}
#ifndef localtime_r
#  define localtime_r tk_localtime_r
#endif
#ifndef gmtime_r
#  define gmtime_r tk_gmtime_r
#endif

#endif /* _MSC_VER */
#endif /* TK_MSVC_SHIM_H */
