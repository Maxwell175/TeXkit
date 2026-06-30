# msvc/CMakeLists.txt - native MSVC build of TeXkit into a single merged static
# library (no MinGW objects, no DLL), consumable directly by an MSVC program.
#
# The XeTeX engine's C is still GENERATED once by the web2c pipeline under MSYS
# (run `sh scripts/build-engine.sh` from an MSYS/MINGW64 shell first); this build
# then compiles that generated C + kpathsea + teckit + pplib + the TeXkit layers
# with `cl` against STATIC vcpkg dependencies.
#
# Configure (from a VS x64 environment), e.g.:
#   cmake -S msvc -B build-msvc -G Ninja ^
#     -DCMAKE_TOOLCHAIN_FILE=C:/src/vcpkg/scripts/buildsystems/vcpkg.cmake ^
#     -DVCPKG_TARGET_TRIPLET=x64-windows-static ^
#     -DVCPKG_INSTALLED=C:/src/vcpkg/installed/x64-windows-static
#   cmake --build build-msvc
#   ctest --test-dir build-msvc --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(texkit_msvc LANGUAGES C CXX)

if(NOT MSVC)
  message(FATAL_ERROR "msvc/CMakeLists.txt targets MSVC only (use the top-level build for GCC/Clang/MinGW).")
endif()

# Default to a RELEASE build: the vcpkg x64-windows-static deps are release
# (/MT, _ITERATOR_DEBUG_LEVEL=0), so a Debug TeXkit (/MTd, IDL=2) would not link.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()
# The x64-windows-static vcpkg deps use the static CRT (/MT); compile TeXkit the
# same way so the final link's RuntimeLibrary matches (else LNK2038/LNK1319).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(TK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(TEXKIT_BUILD_TL "${TK_ROOT}/build-tl" CACHE PATH "engine build dir (web2c codegen output)")
set(VCPKG_INSTALLED "C:/src/vcpkg/installed/x64-windows-static" CACHE PATH "vcpkg static install dir")

set(TL  "${TK_ROOT}/third_party/texlive-source/texk")
set(LBS "${TK_ROOT}/third_party/texlive-source/libs")
set(B   "${TEXKIT_BUILD_TL}/texk")
set(BL  "${TEXKIT_BUILD_TL}/libs")
set(XD  "${TL}/web2c/xetexdir")
set(V   "${VCPKG_INSTALLED}/include")

foreach(_need "${B}/web2c/xetex0.c" "${B}/web2c/xetexd.h" "${V}/harfbuzz/hb.h")
  if(NOT EXISTS "${_need}")
    message(FATAL_ERROR "Missing ${_need}.\n  Run `sh scripts/build-engine.sh` (MSYS) for the engine, and install the static vcpkg deps.")
  endif()
endforeach()

# ---- Shared engine include/define set (MSVC config overrides come FIRST) ------
set(ENG_INC
  "${TK_ROOT}/msvc/include"            # MSVC c-auto.h / config.h / shim overrides
  "${B}/web2c" "${B}/web2c/w2c" "${TL}/web2c" "${TL}" "${B}"
  "${XD}" "${TL}/web2c/synctexdir" "${TL}/web2c/libmd5"
  "${BL}/teckit/include" "${BL}/pplib/include"
  "${V}" "${V}/harfbuzz")
set(ENG_DEF
  WIN32 NO_KPSE_DLL MAKE_KPSE_DLL HAVE_CONFIG_H WITH_GZFILEOP __SyncTeX__
  SYNCTEX_ENGINE_H="synctex-xetex.h" U_STATIC_IMPLEMENTATION
  _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS
  TEXKIT_W2C_CAUTO_REAL="${B}/web2c/w2c/c-auto.h")
set(SHIM "${TK_ROOT}/msvc/include/tk_msvc_shim.h")
# /FI force-includes the shim; /experimental:c11atomics enables <stdatomic.h> (C).
add_compile_options("/FI${SHIM}")
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/experimental:c11atomics>")

# ---- kpathsea ----------------------------------------------------------------
set(_kpse absolute atou cnf concat concat3 concatn db debug dir elt-dirs expand
  extend-fname file-p find-suffix fn fontmap getopt getopt1 hash kdefault knj
  kpathsea line magstep make-suffix mingw32 path-elt pathsearch proginit progname
  readable rm-suffix str-list str-llist tex-file tex-glyph tex-hush tex-make tilde
  uppercasify variable version win32lib xbasename xcalloc xdirname xfopen xfseek
  xfseeko xftell xftello xgetcwd xmalloc xopendir xputenv xrealloc xstat xstrdup)
set(KPSE_SRC "")
foreach(s ${_kpse})
  list(APPEND KPSE_SRC "${TL}/kpathsea/${s}.c")
endforeach()
add_library(tk_kpse STATIC ${KPSE_SRC})
target_include_directories(tk_kpse PRIVATE ${ENG_INC})
target_compile_definitions(tk_kpse PRIVATE ${ENG_DEF})

# ---- engine: web2c lib + xetex C/C++ + generated + synctex + md5 + xetexextra -
set(ENGINE_SRC
  ${TL}/web2c/lib/basechsuffix.c ${TL}/web2c/lib/chartostring.c
  ${TL}/web2c/lib/coredump.c ${TL}/web2c/lib/eofeoln.c ${TL}/web2c/lib/fprintreal.c
  ${TL}/web2c/lib/input2int.c ${TL}/web2c/lib/inputint.c ${TL}/web2c/lib/openclose.c
  ${TL}/web2c/lib/printversion.c ${TL}/web2c/lib/setupvar.c ${TL}/web2c/lib/uexit.c
  ${TL}/web2c/lib/usage.c ${TL}/web2c/lib/version.c ${TL}/web2c/lib/zround.c
  ${XD}/XeTeX_ext.c ${XD}/XeTeX_pic.c ${XD}/trans.c
  ${XD}/image/bmpimage.c ${XD}/image/jpegimage.c ${XD}/image/mfileio.c
  ${XD}/image/numbers.c ${XD}/image/pngimage.c
  ${XD}/XeTeXFontInst.cpp ${XD}/XeTeXFontMgr.cpp ${XD}/XeTeXLayoutInterface.cpp
  ${XD}/XeTeXOTMath.cpp ${XD}/hz.cpp ${XD}/pdfimage.cpp ${XD}/XeTeXFontMgr_FC.cpp
  ${B}/web2c/xetex0.c ${B}/web2c/xetexini.c ${B}/web2c/xetex-pool.c
  ${TL}/web2c/synctexdir/synctex.c ${TL}/web2c/libmd5/md5.c
  ${XD}/xetexextra.c)
add_library(tk_engine STATIC ${ENGINE_SRC})
target_include_directories(tk_engine PRIVATE ${ENG_INC})
target_compile_definitions(tk_engine PRIVATE ${ENG_DEF})
# xetexextra renames main() so the embedded engine has no entry point of its own.
set_source_files_properties(${XD}/xetexextra.c PROPERTIES
  COMPILE_DEFINITIONS "main=texkit_xetex_main")

# ---- bundled libs: teckit (C++) + pplib (C) ----------------------------------
set(TKD "${LBS}/teckit/TECkit-src/source")
set(PP  "${LBS}/pplib/pplib-src/src")
add_library(tk_libs STATIC
  ${TKD}/Compiler.cpp ${TKD}/Engine.cpp ${TKD}/UnicodeNames.cpp
  ${PP}/pparray.c ${PP}/ppcrypt.c ${PP}/ppdict.c ${PP}/ppheap.c ${PP}/ppload.c
  ${PP}/ppstream.c ${PP}/ppxref.c
  ${PP}/util/utilbasexx.c ${PP}/util/utilcrypt.c ${PP}/util/utilflate.c
  ${PP}/util/utilfpred.c ${PP}/util/utiliof.c ${PP}/util/utillog.c
  ${PP}/util/utillzw.c ${PP}/util/utilmd5.c ${PP}/util/utilmem.c
  ${PP}/util/utilmemheap.c ${PP}/util/utilmemheapiof.c ${PP}/util/utilmeminfo.c
  ${PP}/util/utilnumber.c ${PP}/util/utilsha.c)
target_include_directories(tk_libs PRIVATE
  ${BL}/teckit/include ${TKD} ${TKD}/Public-headers ${PP} ${PP}/util ${V})
target_compile_definitions(tk_libs PRIVATE WIN32 _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)

# ---- texkit-core / texkit-std + the MSVC support shim ------------------------
file(GLOB CORE_SRC "${TK_ROOT}/src/core/*.c")
add_library(tk_core STATIC ${CORE_SRC} "${TK_ROOT}/msvc/tk_msvc_support.c")
target_include_directories(tk_core PRIVATE "${TK_ROOT}/include" "${TK_ROOT}/src/core" ${ENG_INC})
target_compile_definitions(tk_core PRIVATE ${ENG_DEF} TEXKIT_BUILD TEXKIT_STATIC TEXKIT_ENGINE_REAL)

file(GLOB STD_SRC "${TK_ROOT}/src/std/*.c")
add_library(tk_std STATIC ${STD_SRC})
target_include_directories(tk_std PRIVATE "${TK_ROOT}/include")
target_compile_definitions(tk_std PRIVATE WIN32 TEXKIT_BUILD TEXKIT_STATIC _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)

# ---- merge the five archives into ONE static lib: texkit.lib ------------------
set(MERGED "${CMAKE_BINARY_DIR}/texkit.lib")
add_custom_command(OUTPUT "${MERGED}"
  COMMAND lib /nologo /OUT:${MERGED}
          $<TARGET_FILE:tk_core> $<TARGET_FILE:tk_std> $<TARGET_FILE:tk_engine>
          $<TARGET_FILE:tk_kpse> $<TARGET_FILE:tk_libs>
  DEPENDS tk_core tk_std tk_engine tk_kpse tk_libs
  COMMENT "Merging TeXkit MSVC static lib -> texkit.lib" VERBATIM)
add_custom_target(texkit-msvc ALL DEPENDS "${MERGED}")

# ---- the vcpkg + system link line a consumer needs ---------------------------
# Link every static lib in the vcpkg release lib dir rather than naming each one
# (lib names like zs.lib / icuin.lib / libexpatMT.lib drift between vcpkg
# versions); the x64-windows-static lib dir holds only the release archives, and
# over-linking is harmless (the linker pulls only what it needs).
file(GLOB TK_VCPKG_LIBS "${VCPKG_INSTALLED}/lib/*.lib")
if(NOT TK_VCPKG_LIBS)
  message(FATAL_ERROR "No .lib files in ${VCPKG_INSTALLED}/lib - set -DVCPKG_INSTALLED to the x64-windows-static install dir.")
endif()
set(TK_SYS_LIBS ws2_32 advapi32 user32 gdi32 ole32 oleaut32 shell32 shlwapi normaliz version)
set(TK_DEP_LIBS ${TK_VCPKG_LIBS} ${TK_SYS_LIBS})
file(WRITE "${CMAKE_BINARY_DIR}/texkit-link-line.txt" "${MERGED};${TK_DEP_LIBS}")

# ---- consumer smoke test (links the merged lib directly) ---------------------
enable_testing()
add_executable(consumer "${TK_ROOT}/tests/consumer/consumer.c")
target_include_directories(consumer PRIVATE "${TK_ROOT}/include")
target_compile_definitions(consumer PRIVATE TEXKIT_STATIC)
add_dependencies(consumer texkit-msvc)
target_link_libraries(consumer PRIVATE "${MERGED}" ${TK_DEP_LIBS})
# kpathsea's win32lib.c emits the UCRT's inline `stat' (_stat64i32) into its
# object, which the linker reports as a duplicate of the CRT's own copy. They are
# the identical function, so allow it (the `cl /MT' driver tolerates it implicitly).
target_link_options(consumer PRIVATE /FORCE:MULTIPLE /IGNORE:4006 /IGNORE:4088)
add_test(NAME consumer COMMAND consumer)
set_tests_properties(consumer PROPERTIES TIMEOUT 120)

# ============================================================================
# SDK + reference examples - parity with the Linux/macOS CI artifacts:
#   * sdk      - headers + texkit.lib + the bundled static deps + the
#                find_package(TeXkit) config + README (self-contained).
#   * examples - the built reference host apps + sample documents.
# ============================================================================
include(CMakePackageConfigHelpers)

# ---- reference example apps (the dependency-light ones) ----------------------
# example_draw uses the C++ facade (TeXkit::core); example_inmemory / _lambda use
# the std seam factories. All three are inside the merged texkit.lib. The qt
# (Qt6) and host (libcurl) examples need heavy deps and are not built here -- the
# same self-skip behaviour they have on a host without those deps.
set(TK_EXAMPLES "")
foreach(_pair "example_draw=cpp" "example_inmemory=c" "example_lambda=cpp")
  string(REPLACE "=" ";" _pp "${_pair}")
  list(GET _pp 0 _exe)
  list(GET _pp 1 _ext)
  set(_src "${TK_ROOT}/examples/${_exe}.${_ext}")
  if(EXISTS "${_src}")
    add_executable(${_exe} "${_src}")
    target_include_directories(${_exe} PRIVATE "${TK_ROOT}/include")
    target_compile_definitions(${_exe} PRIVATE TEXKIT_STATIC)
    add_dependencies(${_exe} texkit-msvc)
    target_link_libraries(${_exe} PRIVATE "${MERGED}" ${TK_DEP_LIBS})
    target_link_options(${_exe} PRIVATE /FORCE:MULTIPLE /IGNORE:4006 /IGNORE:4088)
    list(APPEND TK_EXAMPLES ${_exe})
  endif()
endforeach()

# ---- sdk component -----------------------------------------------------------
install(DIRECTORY "${TK_ROOT}/include/texkit" DESTINATION include COMPONENT sdk
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
install(FILES "${MERGED}" DESTINATION lib COMPONENT sdk)          # merged engine
# The third-party static deps are NOT bundled (parity with the Linux/macOS SDK);
# the consumer supplies them via TEXKIT_DEPS_DIR / TEXKIT_DEP_LIBS -- see the
# generated TeXkitConfig.cmake.
configure_package_config_file(
  "${TK_ROOT}/cmake/TeXkitConfig-msvc.cmake.in"
  "${CMAKE_BINARY_DIR}/TeXkitConfig.cmake"
  INSTALL_DESTINATION lib/cmake/TeXkit
  NO_SET_AND_CHECK_MACRO)
write_basic_package_version_file(
  "${CMAKE_BINARY_DIR}/TeXkitConfigVersion.cmake"
  VERSION 0.1.0 COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_BINARY_DIR}/TeXkitConfig.cmake"
    "${CMAKE_BINARY_DIR}/TeXkitConfigVersion.cmake"
  DESTINATION lib/cmake/TeXkit COMPONENT sdk)
install(FILES "${TK_ROOT}/docs/USING_TEXKIT_SDK.md" DESTINATION . COMPONENT sdk RENAME README.md)

# ---- examples component ------------------------------------------------------
if(TK_EXAMPLES)
  install(TARGETS ${TK_EXAMPLES} RUNTIME DESTINATION bin COMPONENT examples)
endif()
if(EXISTS "${TK_ROOT}/samples")
  install(DIRECTORY "${TK_ROOT}/samples/" DESTINATION share/texkit/samples
          COMPONENT examples FILES_MATCHING PATTERN "*.tex")
endif()
install(FILES "${TK_ROOT}/examples/qt/README.md" DESTINATION share/texkit
        COMPONENT examples RENAME EXAMPLES.md)
