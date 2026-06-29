#!/usr/bin/env bash
# build-windows-dll.sh [MERGED_ARCHIVE] [OUT_DIR] - package the MinGW-built TeXkit
# as a Windows DLL with a clean C ABI, so an MSVC (Visual Studio) program can
# consume it. This is the MinGW->MSVC bridge: the XeTeX engine must be built with
# the GNU toolchain (autotools + GNU C/C++), but downstream hosts can be MSVC --
# the Layer-3 C ABI (__cdecl, __declspec import/export) crosses the boundary
# cleanly, and libstdc++/libgcc are linked statically so the DLL needs no GCC
# runtime DLLs.
#
# Inputs : the merged SDK archive (scripts/merge-sdk-archive.sh -> build/libtexkit.a),
#          which already bundles texkit-core + texkit-std + the whole engine.
# Outputs: <out>/texkit.dll          - the runtime library (exports the C ABI)
#          <out>/texkit.def          - the export list (feed to MSVC `lib /def:`)
#          <out>/libtexkit.dll.a     - MinGW import lib (for MinGW consumers)
#
# MSVC consumer side (run from a VS x64 Developer prompt):
#   lib /def:texkit.def /machine:x64 /out:texkit.lib
#   cl /I <sdk>/include app.c texkit.lib
# then run app.exe with texkit.dll + the MinGW media DLLs (\mingw64\bin) on PATH.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
ARCHIVE="${1:-$ROOT/build/libtexkit.a}"
OUT="${2:-$ROOT/dist/msvc}"
CXX="${CXX:-g++}"
NM="${NM:-nm}"

[ -f "$ARCHIVE" ] || { echo "build-windows-dll: missing $ARCHIVE (build TeXkit first)" >&2; exit 1; }
mkdir -p "$OUT"

# Export only the public texkit_* C ABI (not the engine internals).
SYMS=$("$NM" "$ARCHIVE" | grep -E ' T texkit_' | awk '{print $3}' | sort -u)
{ echo "EXPORTS"; for s in $SYMS; do echo "  $s"; done; } > "$OUT/texkit.def"
echo "build-windows-dll: $(echo "$SYMS" | wc -w) ABI symbols -> $OUT/texkit.def"

# -u forces each ABI object out of the (one-pass indexed) archive -- nothing else
# references them in a DLL; the engine objects they call are pulled transitively.
# Unreferenced objects (lib/main.o, pplib pptest*.o) stay out. ws2_32 + the
# nameoffile/namelength defsyms match the in-tree link (cmake/TeXkitEngineReal).
UFLAGS=""; for s in $SYMS; do UFLAGS="$UFLAGS -Wl,-u,$s"; done
SYS=$(pkg-config --libs harfbuzz harfbuzz-subset graphite2 freetype2 libpng fontconfig icu-uc icu-i18n zlib)

# shellcheck disable=SC2086
"$CXX" -shared -o "$OUT/texkit.dll" \
  $UFLAGS \
  "$ARCHIVE" \
  "$OUT/texkit.def" \
  -static-libstdc++ -static-libgcc \
  -Wl,--defsym=nameoffile=0 -Wl,--defsym=namelength=0 \
  -Wl,--out-implib="$OUT/libtexkit.dll.a" \
  $SYS -lws2_32

echo "build-windows-dll: wrote $OUT/texkit.dll + libtexkit.dll.a"
