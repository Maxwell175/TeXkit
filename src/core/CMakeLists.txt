# texkit-core: the Layer-3 ABI + bridge + the REAL de-globalized, shipout-hooked
# XeTeX engine. texkit_rec_shim bridges the engine's real ship_out into the draw
# seam; texkit_engine_io routes the engine's file/text I/O through the host
# seams. Linked against the vendored engine via texkit::engine-real (built from
# the third_party/texlive-source submodule by cmake/TeXkitEngineReal.cmake).
#
# STATIC only: the engine objects are non-PIC and are linked into the -no-pie
# executables that pull in texkit::engine-real.

add_library(texkit-core STATIC
  texkit_rec_shim.c          # real engine shipout -> draw seam bridge
  texkit_status.c
  texkit_abi.c
  texkit_alloc.c
  texkit_command.c
  texkit_bridge.c
  texkit_engine.c
  texkit_engine_io.c)        # host-seam file/text I/O paths (kpathsea-backed)
add_library(texkit::core ALIAS texkit-core)

target_include_directories(texkit-core
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})   # private internal headers (texkit_internal.h, ...)
# Engine headers (xetexd.h, kpathsea, harfbuzz, ...) as SYSTEM to silence their warnings.
target_include_directories(texkit-core SYSTEM PRIVATE ${TEXKIT_ENGINE_INCLUDES})

target_compile_definitions(texkit-core
  PRIVATE TEXKIT_BUILD TEXKIT_ENGINE_REAL HAVE_CONFIG_H WITH_GZFILEOP __SyncTeX__
  PUBLIC  TEXKIT_STATIC)        # static consumers see undecorated ABI symbols
# On macOS the engine is built with -DXETEX_MAC (CoreText font manager); the core
# glue includes xetexd.h -> XeTeXFontMgr.h, which must match that ABI selection.
if(APPLE)
  target_compile_definitions(texkit-core PRIVATE XETEX_MAC)
endif()

# The engine headers need GNU C extensions. On Linux the engine objects are
# non-PIC so the core is built non-PIC too; on macOS (arm64) all code is PIC.
set_target_properties(texkit-core PROPERTIES
  POSITION_INDEPENDENT_CODE $<IF:$<BOOL:${APPLE}>,ON,OFF>
  C_STANDARD 11
  C_EXTENSIONS ON)

# NOT fully texkit_harden()'d (the engine headers don't pass -Wconversion/-Wshadow/
# -Werror), but DO apply sanitizers so an ASan/UBSan/TSan build instruments our
# engine glue (the leak-fix free path, the bridge, the shim) -- the prebuilt
# engine stays uninstrumented but its malloc/free are interposed for leak checks.
if(NOT MSVC)
  target_compile_options(texkit-core PRIVATE -Wall)
endif()
texkit_apply_sanitizers(texkit-core)

# Threads (C11 _Thread_local + <stdatomic.h>) + the vendored engine link line.
target_link_libraries(texkit-core PUBLIC Threads::Threads texkit::engine-real)

# texkit-core's sources #include the engine's xetexd.h, so the engine (and its
# generated headers) must be built before texkit-core compiles, not just links.
add_dependencies(texkit-core texkit-engine)

message(STATUS "TeXkit: texkit-core links the real XeTeX engine")
