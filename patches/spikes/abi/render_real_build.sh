#!/bin/sh
# Link render_real (real engine + draw hooks + QtGui + fontconfig) reusing the
# core + engine objects already built by build.sh. POSIX sh => proper splitting.
set -e
TK=/mnt/Data2/TeXkit
BUILD=$TK/build-tl/texk/web2c
HERE=$TK/patches/spikes/abi
REENT=$TK/patches/spikes/reent
cd "$BUILD"

# Ensure engine + core objects exist (with hooks). build.sh produces them.
[ -f "$REENT/reent-xetex0.o" ] && [ -f "$HERE/core-texkit_rec_shim.o" ] || sh "$HERE/build.sh" >/dev/null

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

QTCFLAGS=$(pkg-config --cflags Qt6Gui)
QTLIBS=$(pkg-config --libs Qt6Gui)
HOSTLIB="$TK/build/examples/host/libtexkit-host.a -lcurl"

# -fPIC: Qt6 ships protected-visibility symbols; non-PIC refs trigger copy-reloc
# errors. -no-pie: the engine objects are non-PIC, so link a classic executable.
g++ -std=gnu++17 -O2 -g -fPIC -DQT_NO_KEYWORDS -I"$TK/include" -I"$TK/examples/host" $QTCFLAGS \
  -c "$HERE/render_real.cpp" -o "$HERE/render_real.o"
g++ -std=gnu++17 -O2 -g -no-pie -o "$HERE/render_real" "$HERE/render_real.o" \
  $OBJS $ENG $SYS $HOSTLIB $QTLIBS
echo "built: $HERE/render_real"
