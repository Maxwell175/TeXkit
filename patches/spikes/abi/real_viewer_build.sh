#!/bin/sh
# Build the INTERACTIVE Qt viewer linked against the REAL hooked engine, so the
# GUI renders real typeset pages. The document is served to the engine through
# the TeXkit INPUT SEAM (the bundle overlay); format/fonts fall through to
# kpathsea. Reuses the core-real + engine objects from build.sh. POSIX sh.
set -e
TK=/mnt/Data2/TeXkit
BUILD=$TK/build-tl/texk/web2c
HERE=$TK/patches/spikes/abi
REENT=$TK/patches/spikes/reent
QT=$TK/examples/qt
MOC=/usr/lib/qt6/moc
cd "$BUILD"

[ -f "$REENT/reent-xetex0.o" ] && [ -f "$HERE/core-texkit_rec_shim.o" ] || sh "$HERE/build.sh" >/dev/null

OUT=$HERE/realviewer
mkdir -p "$OUT"

"$MOC" "$QT/texcanvas.h"     -o "$OUT/moc_texcanvas.cpp"
"$MOC" "$QT/viewer_window.h" -o "$OUT/moc_viewer_window.cpp"

QTCFLAGS=$(pkg-config --cflags Qt6Widgets Qt6Concurrent Qt6Gui)
QTLIBS=$(pkg-config --libs Qt6Widgets Qt6Concurrent Qt6Gui)
CXXF="-std=gnu++17 -O2 -g -fPIC -DTEXKIT_VIEWER_REAL -DQT_NO_KEYWORDS \
 -I$TK/include -I$QT -I$TK/examples/host $QTCFLAGS"

for s in main viewer_window texcanvas; do
  g++ $CXXF -c "$QT/$s.cpp" -o "$OUT/$s.o"
done
g++ $CXXF -c "$OUT/moc_texcanvas.cpp"     -o "$OUT/moc_texcanvas.o"
g++ $CXXF -c "$OUT/moc_viewer_window.cpp" -o "$OUT/moc_viewer_window.o"

OBJS="$HERE/core-texkit_engine.o $HERE/core-texkit_engine_io.o $HERE/core-texkit_bridge.o \
 $HERE/core-texkit_status.o $HERE/core-texkit_abi.o $HERE/core-texkit_alloc.o \
 $HERE/core-texkit_command.o $HERE/core-texkit_rec_shim.o"
ENG="$REENT/xetexextra-reent.o $REENT/reent-xetex0.o $REENT/reent-xetexini.o \
 $REENT/reent-openclose.o $REENT/reent-setupvar.o \
 synctexdir/xetex-synctex.o xetex-xetex-pool.o libxetex.a"
SYS="-lharfbuzz-subset -lharfbuzz -lgraphite2 -L/usr/lib -licui18n -licuuc -licudata \
 -lpthread -lm $TK/build-tl/libs/teckit/libTECkit.a \
 -lpng16 -lfreetype $TK/build-tl/libs/pplib/libpplib.a \
 -lz libmd5.a -lfontconfig lib/lib.a $REENT/libkpathsea_tk.a -lm"
HOSTLIB="$TK/build/examples/host/libtexkit-host.a -lcurl"

g++ -std=gnu++17 -O2 -g -no-pie -o "$HERE/real_viewer" \
  "$OUT/main.o" "$OUT/viewer_window.o" "$OUT/texcanvas.o" \
  "$OUT/moc_texcanvas.o" "$OUT/moc_viewer_window.o" \
  $OBJS $ENG $SYS $HOSTLIB $QTLIBS
echo "built: $HERE/real_viewer"
