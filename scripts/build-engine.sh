#!/bin/sh
# build-engine.sh [BUILD_DIR] - build the vendored XeTeX engine that texkit-core
# links against, FROM the third_party/texlive-source submodule. Idempotent:
#   1. ensure the submodule is checked out;
#   2. apply TeXkit's patch series onto pristine upstream (de-globalization +
#      TLS kpathsea + library uexit) -- skipped if already applied;
#   3. configure (once) + make the web2c tree with the recorded flags.
#
# This is what makes the engine reproducible from a clean clone:
#   git clone --recursive ... && cmake -S . -B build && cmake --build build
# (cmake/TeXkitEngineReal.cmake invokes this on demand.) Needs the system -dev
# libraries: harfbuzz, icu, freetype2, graphite2, libpng, zlib.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC="$ROOT/third_party/texlive-source"
BUILD="${1:-$ROOT/build-tl}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
PATCH="$ROOT/patches/web2c-tls-context.patch"
PORT="$ROOT/patches/portability.patch"
WINPATCH="$ROOT/patches/windows.patch"
RECCH="$ROOT/patches/texkit-rec.ch"

# 1. Submodule present?
if [ ! -e "$SRC/configure" ]; then
  echo "build-engine: checking out the texlive-source submodule..."
  git -C "$ROOT" submodule update --init --depth 1 third_party/texlive-source
fi

# 1b. Windows: force the engine sources to LF. A checkout made by Git-for-Windows
#     (core.autocrlf=true) leaves CRLF endings, which breaks the build two ways:
#     the LF patch series below no longer applies ("patch does not apply"), and
#     web2c's tangle/codegen can choke on CR. Idempotent: a no-op on Linux/macOS
#     (and on a second run) because `configure' is already LF there. Uses the
#     build's own (MSYS2) git, which honours core.autocrlf=false; utils/ is
#     skipped (asymptote ships symlinks that don't re-checkout on Windows and the
#     engine build never needs them).
case "$(uname -s)" in
  *MINGW*|*MSYS*|*CYGWIN*)
    if grep -qU "$(printf '\r')" "$SRC/configure" 2>/dev/null; then
      echo "build-engine: CRLF checkout detected; renormalizing engine sources to LF..."
      git -C "$SRC" config core.autocrlf false
      git -C "$SRC" config core.eol lf
      git -C "$SRC" ls-files -z -- . ':!:utils' > "$SRC/.tk-lf.z"
      ( cd "$SRC" && xargs -0 rm -f < .tk-lf.z && git checkout-index -f -z --stdin < .tk-lf.z )
      rm -f "$SRC/.tk-lf.z"
    fi
    ;;
esac

# 2. Apply the TeXkit patch series onto pristine upstream (idempotent).
#    reverse-check clean  => already applied  => skip
#    forward-check clean  => pristine         => apply
#    web2c-tls-context.patch : de-globalization + TLS kpathsea + I/O seams
#    portability.patch       : cross-platform/embedding fixes (macOS CoreText
#                              de-glob, non-fatal kpathsea self-location)
apply_patch() {
  _p="$1"; _desc="$2"
  if git -C "$SRC" apply --check -R "$_p" >/dev/null 2>&1; then
    echo "build-engine: $_desc already applied."
  elif git -C "$SRC" apply --check "$_p" >/dev/null 2>&1; then
    echo "build-engine: applying $_desc..."
    git -C "$SRC" apply "$_p"
  else
    echo "build-engine: ERROR - $_p does not apply cleanly" >&2
    echo "  (the submodule may have drifted from the pinned upstream commit)." >&2
    exit 1
  fi
}
# The series is applied as a unit. windows.patch deliberately overlaps the output
# of web2c-tls-context.patch (it replaces the raw __thread the de-globalization
# emits with the portable TK_TLS macro), so the per-patch reverse-check below
# would wrongly fail web2c-tls on an already-fully-patched tree (its postimage was
# since edited) and then error. Guard the whole series with a content sentinel
# (TK_TLS, added by the last patch): present => fully applied => skip; absent =>
# pristine (or a fresh checkout) => apply all three forward. (apply_patch stays
# per-patch so a half-applied tree still self-heals on the forward path.)
if grep -q 'define TK_TLS' "$SRC/texk/kpathsea/types.h" 2>/dev/null; then
  echo "build-engine: TeXkit patch series already applied (TK_TLS sentinel); skipping."
else
  apply_patch "$PATCH" "de-globalization + TLS kpathsea patch"
  apply_patch "$PORT"  "cross-platform/embedding patch"
  # Windows/MinGW build fixes (inert on Linux/macOS: the texmfmp/progname hunks are
  # inside #ifdef WIN32, the BUFSIZ bump is harmless, the weak-symbol guards are
  # #ifdef _MSC_VER, and TK_TLS == __thread on GCC/Clang):
  #   * fixwrites.c: BUFSIZ is only 512 on the Windows CRT -> truncated xetex0.c;
  #   * texmfmp.c:   de-globalize `interrupt' in WIN32 catch_interrupt; #undef the
  #                  win32lib `timezone' macro before <sys/timeb.h>;
  #   * progname.c:  WIN32 kpathsea self-location non-fatal when embedded;
  #   * TK_TLS:      portable thread-local qualifier (__declspec(thread) on MSVC);
  #   * openclose/XeTeX_ext: guard the weak host-seam fallbacks for MSVC.
  apply_patch "$WINPATCH" "Windows/MSVC build fixes"
fi
# The canonical shipout-hook change file (consumed at codegen by texkit-rec.ch;
# the generated-C hooks are (re)applied by patches/spikes/reent/build.sh).
[ -f "$SRC/texk/web2c/xetexdir/texkit-rec.ch" ] || cp "$RECCH" "$SRC/texk/web2c/xetexdir/texkit-rec.ch"

# 3. Configure (once) + build.
#    kpathsea: build the VENDORED kpathsea (NOT --with-system-kpathsea) on every
#    platform. Our patch makes kpse_def_inst thread-local, so the engine must be
#    compiled AND linked against the same modified kpathsea; using the host's
#    system kpathsea headers for the main build would (a) assume a non-TLS
#    kpse_def_inst that mismatches the linked TLS one, and (b) tie the build to
#    whatever kpathsea version the host happens to ship. Building it from the
#    pinned submodule keeps the whole engine consistent and reproducible.
mkdir -p "$BUILD"
if [ ! -f "$BUILD/config.status" ]; then
  echo "build-engine: configuring (xetex, vendored kpathsea, system media libs)..."
  ( cd "$BUILD" && "$SRC/configure" \
      --disable-all-pkgs --enable-web2c --enable-xetex \
      --disable-native-texlive-build --disable-shared \
      --with-system-zlib --with-system-libpng \
      --with-system-freetype2 --with-system-graphite2 --with-system-harfbuzz \
      --with-system-icu \
      CFLAGS="-O2 -g" CXXFLAGS="-O2 -g" )
fi
# Build with -k ("keep going"): two final-LINK steps intentionally fail and are
# fine to skip --
#   * the standalone `tex`/`etex` binaries: the de-globalization qualifies the
#     whole tex-family C to xetex_tls_ctx, so the non-xetex engines do not
#     compile (we never use them);
#   * the standalone `xetex` binary: xetex0.o references the tkrec_* shipout
#     hooks, which the TeXkit shim supplies -- not the stock binary link.
# What we DO need are the libraries/objects texkit-core links (libxetex.a, the
# pool/synctex objects, lib.a, libmd5.a) + the generated headers + teckit/pplib/
# kpathsea, all of which build before those link steps. So: make -k, then assert
# the artifacts exist (make's non-zero exit from the skipped binaries is expected).
# CXXFLAGS=-std=gnu++17: the autotools macro forces -std=gnu++11, but the system
# ICU (>=78) C++ headers need C++17. Passing it via CXXFLAGS appends it after the
# Makefile's -std=gnu++11, and the LAST -std wins -> the C++ font/layout files
# (and thus libxetex.a) compile. CFLAGS (C objects) is unaffected.
# Windows (MinGW): the de-globalization patch switched get_date_and_time() to the
# reentrant gmtime_r/localtime_r (shared-static struct tm was a TSan race across
# instances). MinGW's <time.h> only declares those under _POSIX_THREAD_SAFE_FUNCTIONS,
# so define it for the engine compiles (xetexextra.c #includes lib/texmfmp.c).
# Passed as a make var (overrides the empty Makefile CPPFLAGS); left empty on
# Linux/macOS so the configure-time CPPFLAGS (e.g. Homebrew -I dirs) are preserved.
case "$(uname -s)" in
  *MINGW*|*MSYS*|*CYGWIN*) TK_CPP="CPPFLAGS=-D_POSIX_THREAD_SAFE_FUNCTIONS" ;;
  *)                       TK_CPP="" ;;
esac

echo "build-engine: make -k -j$JOBS (xetex libs/objects; standalone binaries are skipped)..."
( cd "$BUILD" && make -k -j"$JOBS" $TK_CPP CXXFLAGS="-std=gnu++17 -O2 -g" ) || true

# A clean parallel build can race the generated header (xetexd.h, which the
# de-globalization codegen emits the xetex_context struct into) against the
# objects that include it (xetexdir/XeTeX_ext.o, XeTeX_pic.o), leaving libxetex.a
# unbuilt with spurious "xetex_context has no member s_*" errors. The header is
# correct after the first pass, so a serial retry rebuilds the race casualties.
if [ ! -f "$BUILD/texk/web2c/libxetex.a" ]; then
  echo "build-engine: libxetex.a not produced by the parallel pass; serial retry..."
  ( cd "$BUILD" && make -k $TK_CPP CXXFLAGS="-std=gnu++17 -O2 -g" ) || true
fi

# Ensure the vendored (TLS-patched) kpathsea is built even if `make -k` skipped
# it after an unrelated failure (it is an ordinary part of the tree now).
echo "build-engine: make -j$JOBS texk/kpathsea (vendored thread-local kpathsea)..."
( cd "$BUILD/texk/kpathsea" && make -j"$JOBS" $TK_CPP ) || true

LIB="$BUILD/texk/web2c/libxetex.a"
KPA="$BUILD/texk/kpathsea/.libs/libkpathsea.a"
for need in "$LIB" "$KPA"; do
  if [ ! -f "$need" ]; then
    echo "build-engine: ERROR - $need was not produced (a real build failure)" >&2
    exit 1
  fi
done
echo "build-engine: done -> $LIB"
