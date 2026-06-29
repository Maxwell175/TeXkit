#!/bin/sh
# Build the de-globalized, thread-local engine wrapper objects that texkit-core
# links: the four kpse_def_inst-referencing translation units recompiled against
# the VENDORED, thread-local kpathsea, plus a repacked TLS kpathsea archive.
#
# kpathsea's compat default instance `kpse_def_inst' is made __thread (see the
# patch to texk/kpathsea/{kpathsea.c,types.h}), so concurrent engine instances
# get independent discovery state. That makes `kpse_def_inst' a TLS symbol, so
# every object that references it (via macros like kpse_program_name) must be
# compiled against the TLS-aware <kpathsea/types.h>. Only four do (xetexextra.c,
# xetex0.c, xetexini.c, openclose.c, setupvar.c); we recompile just those with
# the vendored kpathsea headers FIRST in the include path so they win over the
# stock objects / lib.a. Run from the web2c build dir.
#
# Cross-platform: paths are derived from this script's location; the compiler is
# ${CC}/${CXX} (clang on macOS, gcc on Linux); system include flags come from
# pkg-config (brew prefixes on macOS, /usr/include on Linux). Outputs (consumed
# by cmake/TeXkitEngineReal.cmake): xetexextra-reent.o, reent-xetex0.o,
# reent-xetexini.o, reent-openclose.o, reent-setupvar.o, libkpathsea_tk.a.
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
BUILDTL="${TEXKIT_BUILD_TL:-$ROOT/build-tl}"   # override for sanitizer engine builds
BUILD="$BUILDTL/texk/web2c"
SRC="$ROOT/third_party/texlive-source/texk/web2c"
CC="${CC:-cc}"; CXX="${CXX:-c++}"; AR="${AR:-ar}"
EXTRA_CFLAGS="$1"   # e.g. -fsanitize=thread
cd "$BUILD"

# texkit-rec draw-seam hooks: ensure the generated engine calls the bridge from
# ship_out/hlist_out. Idempotent + self-healing: if a web2c regen wiped them,
# re-apply the patch (the generated xetex0.c is deterministic across platforms).
grep -q 'tkrec_begin_page' xetex0.c || patch -p0 < "$HERE/../abi/texkit-rec-xetex0.patch"

# Vendored kpathsea headers (TLS types.h) + build-generated c-auto.h, FIRST.
VINC="-I$ROOT/third_party/texlive-source/texk -I$BUILDTL/texk"

# Re-pack the vendored thread-local kpathsea into a clean static archive
# (libtool's .libs/libkpathsea.a symbol table trips `ld: bad value' / cctools ar).
KPA="$HERE/libkpathsea_tk.a"
rm -f "$KPA"; rm -rf "$HERE/kpseobj"; mkdir -p "$HERE/kpseobj"
( cd "$HERE/kpseobj" && "$AR" x "$BUILD/../kpathsea/.libs/libkpathsea.a" && "$AR" crs "$KPA" *.o )

# System library include flags (harfbuzz pulls in glib; +freetype/png/graphite2).
# On Linux this resolves to /usr/include/...; on macOS to the brew prefixes.
PKGINC=$(pkg-config --cflags harfbuzz freetype2 libpng graphite2 icu-uc icu-i18n 2>/dev/null || true)

# Platform define MUST match the engine build: on macOS XeTeX is compiled with
# -DXETEX_MAC, which selects the CoreText font manager (PlatformFontRef =
# CTFontDescriptorRef) over the fontconfig one. Omitting it both fails to compile
# (XeTeXFontMgr.h then needs fontconfig) and would break ABI against libxetex.a.
# On Windows (MinGW) xetexextra.c #includes lib/texmfmp.c, whose de-globalized
# get_date_and_time() uses gmtime_r/localtime_r -- declared by MinGW's <time.h>
# only under _POSIX_THREAD_SAFE_FUNCTIONS (matches scripts/build-engine.sh).
case "$(uname -s)" in
  Darwin)                  PLATDEF="-DXETEX_MAC" ;;
  *MINGW*|*MSYS*|*CYGWIN*) PLATDEF="-D_POSIX_THREAD_SAFE_FUNCTIONS" ;;
  *)                       PLATDEF="" ;;
esac

ENGINC="-I. -I$SRC -I./w2c -I$SRC/xetexdir $PKGINC $PLATDEF -DWITH_GZFILEOP \
 -I$BUILDTL/libs/teckit/include -I$BUILDTL/libs/pplib/include \
 -I$SRC/libmd5 -I$SRC/synctexdir -D__SyncTeX__ -DSYNCTEX_ENGINE_H=\"synctex-xetex.h\""

# The kpse_def_inst-referencing objects, recompiled TLS-aware (vendored kpathsea
# headers first). xetexextra renames main so the engine has no entry point of its
# own; openclose/setupvar use only the lib/kpathsea include set.
eval "$CC" -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -Dmain=texkit_xetex_main -c "$SRC/xetexdir/xetexextra.c" -o "$HERE/xetexextra-reent.o"
eval "$CC" -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -c xetex0.c -o "$HERE/reent-xetex0.o"
eval "$CC" -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -c xetexini.c -o "$HERE/reent-xetexini.o"
eval "$CC" -DHAVE_CONFIG_H $VINC -I. -I$SRC -I./w2c $EXTRA_CFLAGS \
  -Wimplicit -Wreturn-type -O2 -g -c "$SRC/lib/openclose.c" -o "$HERE/reent-openclose.o"
eval "$CC" -DHAVE_CONFIG_H $VINC -I. -I$SRC -I./w2c $EXTRA_CFLAGS \
  -Wimplicit -Wreturn-type -O2 -g -c "$SRC/lib/setupvar.c" -o "$HERE/reent-setupvar.o"

echo "reent/build.sh: built de-globalized engine objects + libkpathsea_tk.a in $HERE"

# Optional standalone reentrancy spike (Linux bring-up harness; not needed by the
# library build). Best-effort: its hand-tuned link line is Linux-oriented.
if [ "${REENT_SPIKE:-0}" = 1 ]; then
  eval "$CC" -DHAVE_CONFIG_H $ENGINC $EXTRA_CFLAGS -O2 -g -c "$HERE/reent_driver.c" -o "$HERE/reent_driver.o"
  eval "$CC" $EXTRA_CFLAGS -O2 -g -c "$HERE/tkrec_noop.c" -o "$HERE/tkrec_noop.o"
  "$CXX" -std=gnu++17 -O2 -g $EXTRA_CFLAGS -o "$HERE/reent_spike" \
    "$HERE/reent_driver.o" "$HERE/xetexextra-reent.o" "$HERE/reent-xetex0.o" \
    "$HERE/reent-openclose.o" "$HERE/reent-setupvar.o" "$HERE/reent-xetexini.o" \
    "$HERE/tkrec_noop.o" \
    synctexdir/xetex-synctex.o xetex-xetex-pool.o libxetex.a \
    -lharfbuzz-subset -lharfbuzz -lgraphite2 -licui18n -licuuc -licudata \
    -lm "$BUILDTL/libs/teckit/libTECkit.a" \
    -lpng16 -lfreetype "$BUILDTL/libs/pplib/libpplib.a" \
    -lz libmd5.a -lfontconfig lib/lib.a "$KPA" -lm \
    && echo "reent/build.sh: built reent_spike" || echo "reent/build.sh: reent_spike link skipped"
fi
