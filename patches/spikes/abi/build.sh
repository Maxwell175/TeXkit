#!/bin/sh
# Build the public-ABI-drives-real-engine spike.  Reuses the reent spike's
# engine objects (built with the TLS-aware kpathsea + renamed main + library
# uexit), compiles the TeXkit core with -DTEXKIT_ENGINE_REAL against the real
# xetex_context, and links a test that uses the public texkit_* C ABI.
set -e
BUILD=/mnt/Data2/TeXkit/build-tl/texk/web2c
SRC=/mnt/Data2/TeXkit/third_party/texlive-source/texk/web2c
TK=/mnt/Data2/TeXkit
REENT=$TK/patches/spikes/reent
HERE=$TK/patches/spikes/abi
cd "$BUILD"

# 1. Build the engine objects + thread-local kpathsea archive (side effect of
#    the reent spike's build): xetexextra-reent.o, reent-xetex0.o,
#    reent-xetexini.o, reent-openclose.o, reent-setupvar.o, libkpathsea_tk.a.
sh "$REENT/build.sh" >/dev/null

# 2. Compile the TeXkit core with the REAL backend.  Needs the public headers,
#    the generated engine header (xetexd.h) + web2c/kpathsea includes.
CORE="texkit_engine texkit_engine_io texkit_bridge texkit_status texkit_abi texkit_alloc texkit_command texkit_rec_shim"
COREINC="-I$TK/include -I$BUILD -I$SRC -I$BUILD/w2c \
 -I/mnt/Data2/TeXkit/third_party/texlive-source/texk -I/mnt/Data2/TeXkit/build-tl/texk \
 -I$SRC/synctexdir -D__SyncTeX__ \
 -I/usr/include/freetype2 -I/usr/include/harfbuzz -I/usr/include/libpng16 -DWITH_GZFILEOP \
 -I/mnt/Data2/TeXkit/build-tl/libs/teckit/include -I/usr/include/glib-2.0 \
 -I/usr/lib/glib-2.0/include -I$SRC/libmd5 -I/mnt/Data2/TeXkit/build-tl/libs/pplib/include"
OBJS=""
for c in $CORE; do
  gcc -std=gnu11 -DTEXKIT_ENGINE_REAL -DHAVE_CONFIG_H $COREINC -O2 -g \
    -c "$TK/src/core/$c.c" -o "$HERE/core-$c.o"
  OBJS="$OBJS $HERE/core-$c.o"
done

# 3. Engine + lib object set shared by both tests.
ENGOBJS="$REENT/xetexextra-reent.o $REENT/reent-xetex0.o $REENT/reent-xetexini.o \
  $REENT/reent-openclose.o $REENT/reent-setupvar.o \
  synctexdir/xetex-synctex.o xetex-xetex-pool.o libxetex.a"
SYSLIBS="-lharfbuzz-subset -lharfbuzz -lgraphite2 -L/usr/lib -licui18n -licuuc -licudata \
  -lpthread -lm /mnt/Data2/TeXkit/build-tl/libs/teckit/libTECkit.a \
  -lpng16 -lfreetype /mnt/Data2/TeXkit/build-tl/libs/pplib/libpplib.a \
  -lz libmd5.a -lfontconfig lib/lib.a $REENT/libkpathsea_tk.a -lm"

# 4. Compile + link each public-ABI test.
for t in test_real_abi test_mem_io test_fmt test_teardown test_realdoc test_logwrite test_fonttd test_realdraw; do
  gcc -std=gnu11 -I$TK/include -O2 -g -c "$HERE/$t.c" -o "$HERE/$t.o"
  g++ -std=gnu++17 -O2 -g -o "$HERE/$t" "$HERE/$t.o" $OBJS $ENGOBJS $SYSLIBS
  echo "built: $HERE/$t"
done
