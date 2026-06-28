cmake_minimum_required(VERSION 3.16)
project(TeXkit
  VERSION 0.1.0
  DESCRIPTION "Embeddable, reentrant XeTeX with host-controlled boundary seams"
  LANGUAGES C CXX)

# ---- Standards: C11 (engine + ABI) and C++17 (facade + examples). ----
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default build type + always emit compile_commands.json for tooling.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Threads is needed by the core (TLS/atomics on some toolchains) and the
# concurrency harness; find it at the top so Threads::Threads is visible in
# every subdirectory (imported targets are directory-scoped otherwise).
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# ---- Options ----
option(TEXKIT_BUILD_STD      "Build the Layer-4 texkit-std opt-in defaults" ON)
option(TEXKIT_BUILD_TESTS    "Build the test/harness suite"                 ON)
option(TEXKIT_BUILD_EXAMPLES "Build the reference host examples"            ON)
option(TEXKIT_WERROR         "Treat warnings as errors"                     ON)

include(TeXkitSanitizers)   # TEXKIT_ASAN / TEXKIT_UBSAN / TEXKIT_TSAN
include(TeXkitTLSModel)     # TEXKIT_TLS_MODEL
# texkit-core IS the real de-globalized XeTeX engine. This module locates/builds
# the vendored engine (from the third_party/texlive-source submodule) and exposes
# texkit::engine-real + TEXKIT_ENGINE_INCLUDES that src/core consumes.
include(TeXkitEngineReal)

# Strict, shared warning set applied to first-party targets only.
if(MSVC)
  set(TEXKIT_WARNINGS /W4)
  if(TEXKIT_WERROR)
    list(APPEND TEXKIT_WARNINGS /WX)
  endif()
else()
  set(TEXKIT_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
  if(TEXKIT_WERROR)
    list(APPEND TEXKIT_WARNINGS -Werror)
  endif()
endif()

# Helper: apply warnings + sanitizers + TLS model uniformly.
function(texkit_harden target)
  target_compile_options(${target} PRIVATE ${TEXKIT_WARNINGS})
  texkit_apply_sanitizers(${target})
  texkit_apply_tls_model(${target})
endfunction()

add_subdirectory(src/core)

if(TEXKIT_BUILD_STD)
  add_subdirectory(src/std)
endif()

# Enable CTest before the subdirectories so example-level self-tests (e.g.
# examples/host/host_selftest) register too, not only tests/.
if(TEXKIT_BUILD_TESTS)
  enable_testing()
endif()

if(TEXKIT_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(TEXKIT_BUILD_TESTS)
  add_subdirectory(tests)
endif()

# Install/export rules: build a relocatable SDK (find_package(TeXkit)) + an
# example-apps bundle. Included last so every target it references is defined.
include(TeXkitInstall)

message(STATUS "TeXkit ${PROJECT_VERSION}: core(dep-free) std=${TEXKIT_BUILD_STD} "
        "tests=${TEXKIT_BUILD_TESTS} examples=${TEXKIT_BUILD_EXAMPLES} "
        "asan=${TEXKIT_ASAN} tls=${TEXKIT_TLS_MODEL}")
