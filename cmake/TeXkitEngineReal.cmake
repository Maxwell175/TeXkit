# TeXkitEngineReal.cmake - wire the de-globalized + shipout-hooked XeTeX engine
# into the build so texkit-core is compiled with -DTEXKIT_ENGINE_REAL and linked
# against the engine objects.
#
# The engine is the large TeX Live web2c build under build-tl/, produced FROM the
# third_party/texlive-source submodule. What this module does:
#   * build the vendored engine ON DEMAND via scripts/build-engine.sh (applies the
#     TeXkit patch series + configure + make) -- a no-op if build-tl/ is current,
#     a ~10-min build on a clean checkout;
#   * (re)build the de-globalized "reent" wrapper objects that bake in the shipout
#     hooks + thread-local kpathsea;
#   * find the system libraries the engine needs (harfbuzz, icu, freetype, ...);
#   * expose an INTERFACE target `texkit::engine-real` carrying the whole link
#     line (wrapped in --start-group for the circular static deps) + an include
#     set for compiling the core against the engine headers.
# Needs the system -dev libraries (harfbuzz/icu/freetype2/graphite2/libpng/zlib).

set(TEXKIT_ENGINE_BUILD_DIR "${CMAKE_SOURCE_DIR}/build-tl/texk/web2c"
    CACHE PATH "TeX Live web2c build dir holding the prebuilt XeTeX engine")
set(TEXKIT_TL_SRC_DIR "${CMAKE_SOURCE_DIR}/third_party/texlive-source/texk/web2c"
    CACHE PATH "TeX Live web2c source dir (engine headers)")
set(TEXKIT_REENT_DIR "${CMAKE_SOURCE_DIR}/patches/spikes/reent"
    CACHE PATH "De-globalized 'reent' engine wrapper objects + build script")
set(TEXKIT_ABI_DIR "${CMAKE_SOURCE_DIR}/patches/spikes/abi"
    CACHE PATH "Shipout-hook patch + spike artifacts")

set(_eng "${TEXKIT_ENGINE_BUILD_DIR}")
set(_reent "${TEXKIT_REENT_DIR}")
set(_buildtl "${CMAKE_SOURCE_DIR}/build-tl")

# --- Build the vendored engine on demand (FROM the submodule). -----------------
# scripts/build-engine.sh applies the patch series, configures, and makes the
# web2c tree. The OUTPUTs below are the engine artifacts downstream consumes; if
# they already exist and are current (the usual case) the command does not run,
# so configuring/building against an existing build-tl/ is fast.
set(_engine_built
  "${_eng}/libxetex.a" "${_eng}/xetexd.h" "${_eng}/xetex0.c"
  "${_eng}/lib/lib.a" "${_eng}/libmd5.a"
  "${_eng}/xetex-xetex-pool.o" "${_eng}/synctexdir/xetex-synctex.o"
  "${_buildtl}/libs/teckit/libTECkit.a" "${_buildtl}/libs/pplib/libpplib.a")
# The engine is a vendored INPUT, built once and never rebuilt by CMake on source
# edits (a re-make regenerates the non-xetex engines whose de-globalized C won't
# compile, and make deletes libxetex.a on failure). So decide at CONFIGURE time:
# if libxetex.a already exists it is prebuilt -> texkit-engine is an empty marker
# (a fresh build dir does NOT re-trigger a build). Only a clean checkout (no
# libxetex.a) wires the build step. (Force a rebuild by removing build-tl/ or
# running scripts/build-engine.sh by hand.)
if(EXISTS "${_eng}/libxetex.a")
  add_custom_target(texkit-engine)   # prebuilt; nothing to do
  message(STATUS "TeXkit: engine prebuilt at ${_eng}/libxetex.a (no build step)")
else()
  add_custom_command(
    OUTPUT ${_engine_built}
    COMMAND sh "${CMAKE_SOURCE_DIR}/scripts/build-engine.sh"
    COMMENT "Building the vendored XeTeX engine (scripts/build-engine.sh; ~10 min on a clean checkout)"
    USES_TERMINAL VERBATIM)
  add_custom_target(texkit-engine DEPENDS ${_engine_built})
  message(STATUS "TeXkit: engine not built; scripts/build-engine.sh will run on first build")
endif()

# --- The de-globalized + hooked engine objects (rebuilt on demand). -----------
# These bake in the shipout hooks (texkit-rec) and the thread-local kpathsea, so
# regenerate them whenever the hook patch or the generated engine source changes.
set(_reent_objs
  "${_reent}/xetexextra-reent.o"
  "${_reent}/reent-xetex0.o"
  "${_reent}/reent-xetexini.o"
  "${_reent}/reent-openclose.o"
  "${_reent}/reent-setupvar.o"
  "${_reent}/libkpathsea_tk.a")

add_custom_command(
  OUTPUT ${_reent_objs}
  COMMAND sh "${_reent}/build.sh"
  DEPENDS
    "${_reent}/build.sh"
    "${_reent}/tkrec_noop.c"
    "${TEXKIT_ABI_DIR}/texkit-rec-xetex0.patch"
    "${_eng}/xetex0.c"
  COMMENT "Building de-globalized + shipout-hooked XeTeX engine objects (reent spike)"
  VERBATIM)
add_custom_target(texkit-engine-objects DEPENDS ${_reent_objs})
add_dependencies(texkit-engine-objects texkit-engine)   # engine before reent wrappers

# --- The rest of the engine link line (prebuilt, not regenerated here). --------
set(_eng_objs
  "${_eng}/synctexdir/xetex-synctex.o"
  "${_eng}/xetex-xetex-pool.o"
  "${_eng}/libxetex.a"
  "${_eng}/lib/lib.a"
  "${_eng}/libmd5.a"
  "${CMAKE_SOURCE_DIR}/build-tl/libs/teckit/libTECkit.a"
  "${CMAKE_SOURCE_DIR}/build-tl/libs/pplib/libpplib.a")

# (All of _reent_objs and _eng_objs are produced on demand by texkit-engine /
# texkit-engine-objects above, so they need not exist at configure time.)

# --- System libraries the engine pulls in. ------------------------------------
set(_sys_needed harfbuzz harfbuzz-subset graphite2 icui18n icuuc icudata
                freetype png16 fontconfig z)
set(_sys_libs "")
foreach(_l IN LISTS _sys_needed)
  find_library(TEXKIT_SYSLIB_${_l} ${_l})
  if(NOT TEXKIT_SYSLIB_${_l})
    message(FATAL_ERROR "TEXKIT_ENGINE_REAL: required system library '${_l}' not found")
  endif()
  list(APPEND _sys_libs "${TEXKIT_SYSLIB_${_l}}")
endforeach()

# --- Engine header include set (for compiling the real core). -----------------
# Mirrors patches/spikes/abi/build.sh COREINC; marked SYSTEM by the consumer.
set(TEXKIT_ENGINE_INCLUDES
  "${_eng}"
  "${TEXKIT_TL_SRC_DIR}"
  "${_eng}/w2c"
  "${CMAKE_SOURCE_DIR}/third_party/texlive-source/texk"
  "${CMAKE_SOURCE_DIR}/build-tl/texk"
  "${TEXKIT_TL_SRC_DIR}/synctexdir"
  "${TEXKIT_TL_SRC_DIR}/libmd5"
  "${CMAKE_SOURCE_DIR}/build-tl/libs/teckit/include"
  "${CMAKE_SOURCE_DIR}/build-tl/libs/pplib/include"
  "/usr/include/freetype2" "/usr/include/harfbuzz" "/usr/include/libpng16"
  "/usr/include/glib-2.0" "/usr/lib/glib-2.0/include"
  CACHE INTERNAL "Engine header dirs for compiling texkit-core")

# --- The link target. ---------------------------------------------------------
# --start-group around objects + archives + system libs resolves the circular
# static dependencies (libxetex <-> kpathsea <-> lib <-> md5) without hand-tuned
# ordering and makes CMake's link-item de-duplication harmless. -no-pie because
# the engine objects are non-PIC.
add_library(texkit-engine-real INTERFACE)
add_dependencies(texkit-engine-real texkit-engine-objects)
target_link_libraries(texkit-engine-real INTERFACE
  "-Wl,--start-group"
  ${_reent_objs}
  ${_eng_objs}
  ${_sys_libs}
  m                       # engine math; inside the group (static libs reference it)
  "-Wl,--end-group"
  stdc++)                 # the engine has C++ objects (font mgr, layout); C exes need it
target_link_options(texkit-engine-real INTERFACE -no-pie)
add_library(texkit::engine-real ALIAS texkit-engine-real)

message(STATUS "TeXkit: real engine wired from ${_eng} (built on demand by scripts/build-engine.sh)")
