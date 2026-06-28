# Using the TeXkit SDK

This bundle is a prebuilt, relocatable TeXkit SDK: the public headers, one
self-contained static archive, and a CMake package config. It is produced by
the project's CI for each platform.

```
include/texkit/*.h, *.hpp        public API (C ABI + C++ facade)
lib/libtexkit.a                  texkit-core + texkit-std + the whole XeTeX engine
lib/cmake/TeXkit/TeXkitConfig.cmake   find_package(TeXkit) support
```

Everything — texkit-core, texkit-std, and the de-globalized, shipout-hooked
XeTeX engine (xetex, kpathsea, teckit, pplib, ...) — is merged into the single
`libtexkit.a`, with all the circular static dependencies resolved inside it. You
just link that one archive plus the system libraries it pulls in.

## With CMake (recommended)

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_app C)

find_package(TeXkit REQUIRED)        # point CMAKE_PREFIX_PATH at this SDK

add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE TeXkit::core)   # or TeXkit::std
```

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/this/sdk
cmake --build build
```

`TeXkit::core` and `TeXkit::std` carry the include path, the `TEXKIT_STATIC`
definition, `-no-pie` (the engine objects are non-PIC), and the full system-
library link line — so no manual flags are needed. `tests/consumer` in the
source tree is a complete working example.

## Without CMake

Linux:

```sh
cc -no-pie main.c -I/path/to/sdk/include /path/to/sdk/lib/libtexkit.a \
   $(pkg-config --libs harfbuzz harfbuzz-subset graphite2 freetype2 \
                       libpng fontconfig icu-uc icu-i18n zlib) \
   -lstdc++ -lm -lpthread -o my_app
```

macOS (CoreText font manager + Objective-C runtime via the frameworks; two weak
engine symbols are allowed undefined):

```sh
cc main.c -I/path/to/sdk/include /path/to/sdk/lib/libtexkit.a \
   $(pkg-config --libs harfbuzz harfbuzz-subset graphite2 freetype2 \
                       libpng fontconfig icu-uc icu-i18n zlib) \
   -lc++ -framework ApplicationServices -framework Cocoa \
   -Wl,-U,_nameoffile -Wl,-U,_namelength -o my_app
```

## System libraries

The bundled engine links against these libraries at the consumer side; install
their development packages and have `pkg-config` available.

- Debian/Ubuntu: `libharfbuzz-dev` · `libgraphite2-dev` · `libicu-dev` ·
  `libfreetype-dev` · `libpng-dev` · `libfontconfig1-dev` · `zlib1g-dev`
- macOS (Homebrew): `harfbuzz` · `graphite2` · `icu4c` · `freetype` · `libpng` ·
  `fontconfig`. icu4c is keg-only, so point `PKG_CONFIG_PATH` at its `.pc` dir.

`find_package(TeXkit)` resolves them with `pkg-config` and fails clearly if one
is missing.

## Platform support

Linux and macOS (Apple Silicon) are fully supported. Windows artifacts are
produced on a best-effort, experimental basis (MSYS2/MinGW).
