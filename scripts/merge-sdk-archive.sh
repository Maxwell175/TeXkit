#!/bin/sh
# merge-sdk-archive.sh CORE_A STD_A OUT_A - pack texkit-core + texkit-std + the
# whole de-globalized XeTeX engine into ONE relocatable static archive.
#
# Why a single archive: the engine, kpathsea, and texkit-core reference each
# other circularly (the engine's ship_out calls back into texkit-core's tkrec_*
# shipout hooks; libxetex <-> kpathsea <-> lib <-> md5). Inside one indexed
# archive the linker resolves all of that itself, so a downstream project just
# links `libtexkit.a` + the system libraries -- no --start-group, no link-order
# rules, no CMake link-group gymnastics.
#
# The TLS-aware "reent" objects (recompiled against the thread-local kpathsea)
# replace two stock objects -- lib.a's openclose.o + setupvar.o, which reference
# kpse_def_inst as NON-TLS and would clash with the thread-local definition. We
# drop those two from lib.a and add the reent versions instead. (libxetex.a has
# no stock xetex0/xetexini to collide with; those exist only as reent objects.)
#
# Toolchain: GNU ar (MRI scripts) on Linux; Apple libtool (-static) on macOS,
# where ar lacks -M. Both produce an indexed archive that links in one pass.
set -e

CORE_A="$1"; STD_A="$2"; OUT_A="$3"
if [ -z "$CORE_A" ] || [ -z "$STD_A" ] || [ -z "$OUT_A" ]; then
  echo "usage: $0 CORE_A STD_A OUT_A" >&2; exit 2
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd)
ENG="$ROOT/build-tl/texk/web2c"
REENT="$ROOT/patches/spikes/reent"

# On Windows, GNU ar/ranlib are native MinGW tools that do not understand MSYS
# paths (/c/...) from `pwd`; the MRI addmod/addlib lines then fail with "can't
# open file". Convert every path the archiver sees to a mixed (C:/...) path it
# can open. (cygpath exists only under MSYS2/Cygwin.)
case "$(uname -s)" in
  *MINGW*|*MSYS*|*CYGWIN*)
    ROOT=$(cygpath -m "$ROOT");     ENG=$(cygpath -m "$ENG")
    REENT=$(cygpath -m "$REENT");   OUT_A=$(cygpath -m "$OUT_A")
    CORE_A=$(cygpath -m "$CORE_A"); STD_A=$(cygpath -m "$STD_A")
    ;;
esac

# Engine inputs (built before this runs), in link order. The reent objects come
# before the stock archives so their symbols win; lib.a's two TLS-clashing stock
# objects (openclose.o, setupvar.o) are dropped -- the reent versions replace
# them and define everything else lib.a's stock copies would (e.g. uexit), so the
# stock objects are never needed.
REENT_OBJS="$REENT/xetexextra-reent.o $REENT/reent-xetex0.o $REENT/reent-xetexini.o $REENT/reent-openclose.o $REENT/reent-setupvar.o"
ENG_OBJS="$ENG/xetex-xetex-pool.o $ENG/synctexdir/xetex-synctex.o"

for f in "$CORE_A" "$STD_A" $REENT_OBJS $ENG_OBJS \
         "$ENG/libxetex.a" "$ENG/lib/lib.a" "$ENG/libmd5.a" \
         "$ROOT/build-tl/libs/teckit/libTECkit.a" \
         "$ROOT/build-tl/libs/pplib/libpplib.a" "$REENT/libkpathsea_tk.a"; do
  [ -f "$f" ] || { echo "merge-sdk-archive: missing input $f" >&2; exit 1; }
done

rm -f "$OUT_A"
case "$(uname -s)" in
  Darwin)
    # Apple libtool combines archives + objects into one indexed static lib (ar
    # here has no -M). It cannot drop members from an input archive, so feed it a
    # pre-filtered lib.a (the stock openclose.o/setupvar.o extracted out).
    WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
    ( cd "$WORK" && ar x "$ENG/lib/lib.a" && rm -f openclose.o setupvar.o &&
      libtool -static -o lib-filtered.a ./*.o )
    # shellcheck disable=SC2086
    libtool -static -o "$OUT_A" \
      "$CORE_A" "$STD_A" $REENT_OBJS $ENG_OBJS \
      "$ENG/libxetex.a" "$WORK/lib-filtered.a" "$ENG/libmd5.a" \
      "$ROOT/build-tl/libs/teckit/libTECkit.a" "$ROOT/build-tl/libs/pplib/libpplib.a" \
      "$REENT/libkpathsea_tk.a"
    ;;
  *)
    AR="${AR:-ar}"; RANLIB="${RANLIB:-ranlib}"
    # GNU ar MRI: addlib unpacks an archive's members (pulled on demand at link
    # time); addmod adds a single object. Drop the two stock objects after
    # unpacking lib.a; member order keeps the reent definitions ahead of them.
    {
      echo "create $OUT_A"
      echo "addlib $CORE_A"
      echo "addlib $STD_A"
      for o in $REENT_OBJS $ENG_OBJS; do echo "addmod $o"; done
      echo "addlib $ENG/libxetex.a"
      echo "addlib $ENG/lib/lib.a"
      echo "delete openclose.o"
      echo "delete setupvar.o"
      echo "addlib $ENG/libmd5.a"
      echo "addlib $ROOT/build-tl/libs/teckit/libTECkit.a"
      echo "addlib $ROOT/build-tl/libs/pplib/libpplib.a"
      echo "addlib $REENT/libkpathsea_tk.a"
      echo save
      echo end
    } | "$AR" -M
    "$RANLIB" "$OUT_A"
    ;;
esac

echo "merge-sdk-archive: wrote $OUT_A ($(ar t "$OUT_A" | wc -l | tr -d ' ') members)"
