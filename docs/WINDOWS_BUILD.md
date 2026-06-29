# Building TeXkit on Windows

TeXkit builds and passes its full test suite on Windows. Because the XeTeX engine
is a **web2c / autotools** build that needs the GNU toolchain (a `configure` +
`make` pipeline, GNU C extensions, GNU-ld semantics), the engine **must** be built
with **MinGW-w64** (an MSVC engine build is not possible). Everything downstream of
the engine's Layer-3 **C ABI**, however, can be built with **MSVC / Visual
Studio** — see [MSVC consumers](#msvc-consumers).

This mirrors the CI Windows job, but unlike CI it is fully green (CI marks Windows
`continue-on-error`).

## 1. Toolchain (MinGW-w64 via MSYS2)

Install MSYS2 and, from a **MINGW64** shell, the toolchain + dev libraries:

```sh
pacman -S --needed \
  base-devel git perl autoconf automake-wrapper libtool pkgconf \
  mingw-w64-x86_64-toolchain mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja \
  mingw-w64-x86_64-harfbuzz mingw-w64-x86_64-icu mingw-w64-x86_64-freetype \
  mingw-w64-x86_64-graphite2 mingw-w64-x86_64-libpng mingw-w64-x86_64-zlib \
  mingw-w64-x86_64-fontconfig mingw-w64-x86_64-curl
# optional (examples/qt): mingw-w64-x86_64-qt6-base
```

Run every build command below from a **MINGW64** shell.

> **Line endings.** A Windows checkout with `git config core.autocrlf=true` turns
> the LF patch series and shell scripts into CRLF, which breaks both `git apply`
> and the engine codegen. The repo ships a `.gitattributes` that forces LF on all
> text; if you cloned before it existed, run `git add --renormalize .`. The engine
> submodule is re-normalized to LF automatically by `scripts/build-engine.sh`.

## 2. Build

```sh
git submodule update --init --depth 1 third_party/texlive-source
sh scripts/build-engine.sh          # ~10-15 min: patches + configure + make the engine
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure     # 9/9 pass
```

`scripts/build-engine.sh` builds the vendored XeTeX engine from the
`third_party/texlive-source` submodule + the TeXkit patch series. The fonts used
by `host_selftest` need DejaVu installed and visible to fontconfig:

```sh
pacman -S --needed mingw-w64-x86_64-ttf-dejavu
# add <msys>/mingw64/share/fonts to fontconfig (a local.conf <dir>), then: fc-cache -f
```

### SDK + downstream consumer (as CI does)

```sh
cmake --install build --component sdk      --prefix dist/sdk
cmake --install build --component examples --prefix dist/examples
cmake -S tests/consumer -B build-consumer -G Ninja -DCMAKE_PREFIX_PATH="$PWD/dist/sdk"
cmake --build build-consumer && ctest --test-dir build-consumer --output-on-failure
```

## MSVC consumers

The engine is MinGW, but a host application can be **MSVC**. Package TeXkit as a
DLL exposing the Layer-3 C ABI, then link it from MSVC via an import library:

```sh
# (MINGW64) build texkit.dll + texkit.def + libtexkit.dll.a from the merged SDK lib
sh scripts/build-windows-dll.sh        # -> dist/msvc/
```

```bat
:: (VS x64 Developer prompt) make an MSVC import lib and build an MSVC consumer
lib /def:dist\msvc\texkit.def /machine:x64 /out:dist\msvc\texkit.lib
cl /I include app.c dist\msvc\texkit.lib            :: C ABI
cl /EHsc /std:c++17 /I include app.cpp dist\msvc\texkit.lib   :: or the C++ facade (texkit.hpp)
```

Run the resulting `.exe` with `dist\msvc` (texkit.dll) and `<msys>\mingw64\bin`
(the harfbuzz/icu/freetype/... DLLs) on `PATH`. `texkit.dll` links libstdc++/libgcc
statically, so no GCC runtime DLLs are needed and the C++ runtime never crosses the
ABI boundary. Both `tests/consumer/consumer.c` and the `texkit.hpp` facade build
and run this way.

## Why these are the seams

| Concern | Resolution |
|---------|-----------|
| Engine codegen + link | MinGW only (autotools, GNU C ext, GNU-ld) |
| Host / app code | MinGW **or** MSVC, via the C ABI + a DLL |
| C++ facade (`texkit.hpp`) | header-only over the C ABI; compiles under MSVC |

## Windows-specific fixes (already in the tree)

The Windows port required these durable fixes (all applied automatically by the
build; documented here for maintainers):

- **`.gitattributes`** — force LF so the patch series / shell scripts survive an
  `autocrlf=true` checkout.
- **`scripts/build-engine.sh`** — re-normalize the engine submodule to LF on
  Windows; `-D_POSIX_THREAD_SAFE_FUNCTIONS` (MinGW gates `gmtime_r`/`localtime_r`
  behind it); a serial make retry for a generated-header (`xetexd.h`) race.
- **`patches/web2c-tls-context.patch`** — `#undef s_host` before the de-globalized
  `xetex_context` struct (`<inaddr.h>` defines `s_host` as a macro on Windows).
- **`patches/windows.patch`** (inert on Linux/macOS — guarded by `_MSC_VER` /
  `WIN32`, or benign elsewhere). These serve both the MinGW fixes and the native
  MSVC port (below):
  - `fixwrites.c`: bump `BUFSIZ`-sized line buffers (only 512 on the Windows CRT)
    so long de-globalized lines don't overflow → segfault → truncated `xetex0.c`;
  - `texmfmp.c`: de-globalize `interrupt` in the WIN32 `catch_interrupt` branch;
    `#undef timezone` before `<sys/timeb.h>` (kpathsea's win32lib.h macro collides);
  - `progname.c`: make WIN32 kpathsea self-location non-fatal when embedded
    (both the `__MINGW32__` and MSVC branches);
  - **`TK_TLS`** portable thread-local macro (`__declspec(thread)` on MSVC,
    `__thread` on GCC/Clang) replacing the raw `__thread` the de-globalization
    introduced (`types.h`, `kpathsea.c`, `lib.h`, `texmfmp.c`/`.h`, `synctex.c`);
  - `openclose.c` / `XeTeX_ext.c`: guard the `__attribute__((weak))` host-seam
    fallbacks for MSVC (no weak symbols; the strong host versions in
    `texkit_engine_io.c` are always linked).
- **`cmake/TeXkitEngineReal.cmake` / `TeXkitConfig.cmake.in`** — MinGW link line:
  `ws2_32` (engine `--ipc` Winsock) + `--defsym=nameoffile=0`/`namelength=0`
  (left weak/undefined on Linux/macOS).
- **`scripts/merge-sdk-archive.sh`** — `cygpath -m` so native `ar`/`ranlib` get
  Windows paths.
- **`src/core/texkit_engine.c`** — portable mutex: C11 `<threads.h>` on MSVC,
  `pthread` on GCC/Clang.

## Native MSVC build (a static lib, no DLL)

The whole engine **also** builds with **MSVC `cl`** — no MinGW objects, no DLL —
into a single static `texkit.lib` that an MSVC program links directly. The codegen
still runs once under MSYS (`scripts/build-engine.sh`) to *generate* the C; MSVC
then compiles that generated C + kpathsea + teckit + pplib + the texkit layers
against **static vcpkg deps**. This is driven by a dedicated CMake project,
`msvc/CMakeLists.txt`.

```bat
:: 1. static MSVC deps (once)
vcpkg install zlib libpng freetype graphite2 harfbuzz[graphite2,icu] icu fontconfig --triplet x64-windows-static

:: 2. generate the engine C (from an MSYS/MINGW64 shell): sh scripts/build-engine.sh

:: 3. configure + build + test, from a VS x64 Developer prompt
cmake -S msvc -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ^
      -DVCPKG_INSTALLED=C:/src/vcpkg/installed/x64-windows-static
cmake --build build-msvc --config RelWithDebInfo
ctest  --test-dir build-msvc -C RelWithDebInfo --output-on-failure
```

This produces `build-msvc/texkit.lib` (core + std + engine + kpathsea + teckit +
pplib merged) and builds/runs `tests/consumer/consumer.c` against it (no DLL). The
CMake project writes the full consumer link line (the vcpkg `.lib`s + the Windows
system libs) to `build-msvc/texkit-link-line.txt` for downstream use.

What `msvc/CMakeLists.txt` handles, so you don't have to: `/MT` static CRT to match
the deps; `/std:c11 /experimental:c11atomics` (texkit-core) + `/std:c++17 /EHsc`
(C++ units); `/DNO_KPSE_DLL /DMAKE_KPSE_DLL`; the MSVC config overrides in
`msvc/include/` ahead of the MinGW-generated `c-auto.h` (path fed in via
`TEXKIT_W2C_CAUTO_REAL`); `/FI tk_msvc_shim.h` (neutralizes `__attribute__`, maps
`strdup`/`gmtime_r`/`localtime_r`); `msvc/tk_msvc_support.c` (`gettimeofday`);
kpathsea `getopt`/`win32lib` (MSVC's CRT lacks `getopt_long_only`); and
`/FORCE:MULTIPLE` for the one duplicate inline-CRT `stat` symbol.

> A DLL bridge for MinGW consumers is also available
> (`scripts/build-windows-dll.sh`, above) if you'd rather link a DLL than the
> static lib.
