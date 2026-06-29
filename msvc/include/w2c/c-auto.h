/* MSVC web2c c-auto.h override: pull the autotools-generated config, then undo
   the POSIX feature assumptions that are false on MSVC so the engine does not try
   to include <sys/time.h>, <unistd.h>, etc. Shadows the real one via an earlier
   -I; the real file's include guard makes the include a no-op if already pulled.

   The path to the generated config is provided by the build (not hard-coded) via
   TEXKIT_W2C_CAUTO_REAL, e.g.
       cl /DTEXKIT_W2C_CAUTO_REAL="\"<build-tl>/texk/web2c/w2c/c-auto.h\"" ...
   (CMake sets it from the engine build dir). */
#ifndef TK_W2C_C_AUTO_OVERRIDE
#define TK_W2C_C_AUTO_OVERRIDE
#ifdef TEXKIT_W2C_CAUTO_REAL
#include TEXKIT_W2C_CAUTO_REAL
#endif
#undef HAVE_SYS_TIME_H
#undef HAVE_SYS_TIMES_H
#undef HAVE_UNISTD_H
#undef HAVE_PWD_H
#undef HAVE_SYS_WAIT_H
#undef HAVE_SYS_PARAM_H
#undef HAVE_SYS_RESOURCE_H
#undef HAVE_DIRENT_H
#undef HAVE_GETRUSAGE
#endif
