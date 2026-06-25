#!/bin/sh
# regen-web2c.sh -- re-run the web2c codegen pipeline after editing the
# generators (web2c/fixwrites.c, web2c/splitup.c) or the engine headers
# (cpascal.h, texmfmp.h).  REQUIRED before the spike build.sh scripts whenever
# those source files change, because the spikes compile the GENERATED engine C
# (xetex0.c / xetexini.c / xetexd.h), which only picks up a fixwrites/splitup
# change after regeneration.
#
# Steps:
#   1. rebuild fixwrites + splitup from source;
#   2. force-regenerate xetex0.c / xetexini.c / xetexd.h / xetexcoerce.h from
#      the tangled xetex.p through ./web2c-sh (web2c -> fixwrites -> splitup);
#   3. recompile ONLY XeTeX_ext.o (pure C; the weak tk_text_* text-seam
#      passthrough defaults live here) and splice it into libxetex.a so the
#      standalone xetex and the reent spike link the funnel symbols.  (A full
#      `make libxetex.a` is avoided: the system ICU C++ headers now require
#      C++17 and the Makefile compiles the C++ layout files with an older
#      standard, which fails -- unrelated to TeXkit.)
set -e
BUILD=/mnt/Data2/TeXkit/build-tl/texk/web2c
cd "$BUILD"

echo "regen[1/3] rebuilding fixwrites + splitup ..."
( cd web2c && make fixwrites splitup >/dev/null )

echo "regen[2/3] regenerating xetex0.c/xetexini.c/xetexd.h/xetexcoerce.h ..."
# Remove the generated C AND the `xetex-web2c' stamp -- otherwise an up-to-date
# stamp makes `make xetex-web2c' a no-op and the deleted files are not rebuilt.
rm -f xetex0.c xetexini.c xetexd.h xetexcoerce.h xetex-web2c
make xetex-web2c >/dev/null
grep -q 's_tk_text' xetexd.h || { echo "ERROR: s_tk_text not injected into xetexd.h"; exit 1; }
grep -q 'tkputc' xetex0.c   || { echo "ERROR: tkputc funnel not emitted into xetex0.c"; exit 1; }

echo "regen[3/3] recompiling XeTeX_ext.o + the patched C++ font objects, splicing into libxetex.a ..."
make xetexdir/libxetex_a-XeTeX_ext.o >/dev/null
# The font-teardown / reentrancy fixes also touch two C++ files: deleteLayoutEngine
# (XeTeXLayoutInterface.cpp, frees the leaked engine record) and the font-manager
# terminate (XeTeXFontMgr_FC.cpp, persist ICU converters across runs).  They MUST
# be rebuilt with -std=gnu++17 (system ICU 78 needs C++17; the Makefile default
# -std=gnu++11 fails -- unrelated to TeXkit) and re-spliced, else a fresh regen
# links the old (crashing) C++ font code.
make xetexdir/libxetex_a-XeTeXLayoutInterface.o CXXFLAGS="-std=gnu++17 -O2 -g" >/dev/null
make xetexdir/libxetex_a-XeTeXFontMgr_FC.o    CXXFLAGS="-std=gnu++17 -O2 -g" >/dev/null
ar r libxetex.a xetexdir/libxetex_a-XeTeX_ext.o \
                xetexdir/libxetex_a-XeTeXLayoutInterface.o \
                xetexdir/libxetex_a-XeTeXFontMgr_FC.o
nm libxetex.a 2>/dev/null | grep -q 'W tk_text_putc' \
  || { echo "ERROR: weak tk_text_putc not in libxetex.a"; exit 1; }
grep -q 's_tk_fonthwm' xetexd.h || { echo "ERROR: s_tk_fonthwm not injected into xetexd.h"; exit 1; }

echo "regen: OK (engine C regenerated; text-output funnel + per-font teardown/reentrancy fixes in place)"
