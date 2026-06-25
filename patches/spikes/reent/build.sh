#!/bin/sh
# Build the reentrancy/concurrency spike: link the de-globalized engine with our
# driver (owns main() + uexit()) against a VENDORED, thread-local kpathsea.
#
# kpathsea's compat default instance `kpse_def_inst' is made __thread (see the
# patch to texk/kpathsea/{kpathsea.c,types.h}), so concurrent engine instances
# get independent discovery state.  That makes `kpse_def_inst' a TLS symbol, so
# every object that references it (via macros like kpse_program_name) must be
# compiled against the TLS-aware <kpathsea/types.h>.  Only four do
# (texmfmp.c, xetex0.c, openclose.c, setupvar.c); we recompile just those with
# the vendored kpathsea headers FIRST in the include path and link them ahead of
# the stock objects / lib.a so they win.  Run from the web2c build dir.
set -e
BUILD=/mnt/Data2/TeXkit/build-tl/texk/web2c
SRC=/mnt/Data2/TeXkit/third_party/texlive-source/texk/web2c
HERE=/mnt/Data2/TeXkit/patches/spikes/reent
cd "$BUILD"

EXTRA_CFLAGS="$1"   # e.g. -fsanitize=thread

# 0a. texkit-rec draw-seam hooks: ensure the generated engine calls the bridge
#     from ship_out/hlist_out. Idempotent + self-healing: if a web2c regen wiped
#     them, re-apply the patch. (The canonical upstream form is texkit-rec.ch;
#     this hand-applied patch is the bring-up spike.)
grep -q 'tkrec_begin_page' xetex0.c || patch -p0 < "$HERE/../abi/texkit-rec-xetex0.patch"

# Vendored kpathsea headers (TLS types.h) + build-generated c-auto.h, FIRST.
VINC="-I/mnt/Data2/TeXkit/third_party/texlive-source/texk -I/mnt/Data2/TeXkit/build-tl/texk"

# 0. Re-pack the vendored thread-local kpathsea into a clean static archive
#    (libtool's .libs/libkpathsea.a symbol table trips `ld: bad value').
KPA="$HERE/libkpathsea_tk.a"
rm -f "$KPA"; rm -rf "$HERE/kpseobj"; mkdir -p "$HERE/kpseobj"
( cd "$HERE/kpseobj" && ar x "$BUILD/../kpathsea/.libs/libkpathsea.a" && ar crs "$KPA" *.o )

ENGINC="-I. -I$SRC -I./w2c -I$SRC/xetexdir -I/usr/include -I/usr/include/freetype2 \
 -I/usr/include/libpng16 -DWITH_GZFILEOP -I/mnt/Data2/TeXkit/build-tl/libs/teckit/include \
 -I/usr/include/harfbuzz -I/usr/include/glib-2.0 -I/usr/lib/glib-2.0/include \
 -I/usr/include/sysprof-6 -pthread -I/mnt/Data2/TeXkit/build-tl/libs/pplib/include \
 -I$SRC/libmd5 -I$SRC/synctexdir -D__SyncTeX__ -DSYNCTEX_ENGINE_H=\"synctex-xetex.h\""

# 1. driver (needs xetexd.h; no kpathsea refs of its own)
eval gcc -DHAVE_CONFIG_H $ENGINC $EXTRA_CFLAGS -O2 -g -c "$HERE/reent_driver.c" -o "$HERE/reent_driver.o"

# 2. the four kpse_def_inst-referencing objects, recompiled TLS-aware.
eval gcc -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -Dmain=texkit_xetex_main -c "$SRC/xetexdir/xetexextra.c" -o "$HERE/xetexextra-reent.o"
eval gcc -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -c xetex0.c -o "$HERE/reent-xetex0.o"
eval gcc -DHAVE_CONFIG_H $VINC $ENGINC $EXTRA_CFLAGS -Wimplicit -Wreturn-type -O2 -g \
  -c xetexini.c -o "$HERE/reent-xetexini.o"
eval gcc -DHAVE_CONFIG_H $VINC -I. -I$SRC -I./w2c -I/usr/include $EXTRA_CFLAGS \
  -Wimplicit -Wreturn-type -O2 -g -c "$SRC/lib/openclose.c" -o "$HERE/reent-openclose.o"
eval gcc -DHAVE_CONFIG_H $VINC -I. -I$SRC -I./w2c -I/usr/include $EXTRA_CFLAGS \
  -Wimplicit -Wreturn-type -O2 -g -c "$SRC/lib/setupvar.c" -o "$HERE/reent-setupvar.o"

# 2b. no-op draw-seam hooks: the hooked engine (texkit-rec) references tkrec_*,
#     which this draw-seam-less harness satisfies with no-ops (the real shim is
#     linked only by the ABI/draw tests).
eval gcc $EXTRA_CFLAGS -O2 -g -c "$HERE/tkrec_noop.c" -o "$HERE/tkrec_noop.o"

# 3. link: reent objects (incl. TLS-aware openclose/setupvar) BEFORE lib.a so
#    they win; reent-xetex0.o replaces xetex-xetex0.o; vendored kpathsea last.
g++ -std=gnu++17 -O2 -g $EXTRA_CFLAGS -o "$HERE/reent_spike" \
  "$HERE/reent_driver.o" "$HERE/xetexextra-reent.o" "$HERE/reent-xetex0.o" \
  "$HERE/reent-openclose.o" "$HERE/reent-setupvar.o" "$HERE/reent-xetexini.o" \
  "$HERE/tkrec_noop.o" \
  synctexdir/xetex-synctex.o xetex-xetex-pool.o \
  libxetex.a \
  -lharfbuzz-subset -lharfbuzz -lgraphite2 -L/usr/lib -licui18n -licuuc -licudata \
  -lpthread -lm /mnt/Data2/TeXkit/build-tl/libs/teckit/libTECkit.a \
  -lpng16 -lfreetype /mnt/Data2/TeXkit/build-tl/libs/pplib/libpplib.a \
  -lz libmd5.a -lfontconfig lib/lib.a \
  "$KPA" -lm
echo "built: $HERE/reent_spike (vendored thread-local kpathsea)"
