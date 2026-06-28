# TeXkitSanitizers.cmake — opt-in AddressSanitizer / UBSan / ThreadSanitizer
# wiring for the leak and concurrency harnesses. This module only toggles
# compile/link flags.
#
# Usage:
#   include(TeXkitSanitizers)
#   texkit_apply_sanitizers(<target>)
# Controlled by cache options TEXKIT_ASAN / TEXKIT_UBSAN / TEXKIT_TSAN.

option(TEXKIT_ASAN  "Build with AddressSanitizer"            OFF)
option(TEXKIT_UBSAN "Build with UndefinedBehaviorSanitizer" OFF)
option(TEXKIT_TSAN  "Build with ThreadSanitizer"            OFF)

if(TEXKIT_ASAN AND TEXKIT_TSAN)
  message(FATAL_ERROR "TEXKIT_ASAN and TEXKIT_TSAN are mutually exclusive")
endif()

# Collect the flag list once so the message is printed a single time.
set(_texkit_san_flags "")
if(TEXKIT_ASAN)
  list(APPEND _texkit_san_flags -fsanitize=address -fno-omit-frame-pointer)
endif()
if(TEXKIT_UBSAN)
  # Trap-on-error keeps the harness deterministic; flip to -fno-sanitize-recover for a soft report.
  list(APPEND _texkit_san_flags -fsanitize=undefined -fno-omit-frame-pointer)
endif()
if(TEXKIT_TSAN)
  list(APPEND _texkit_san_flags -fsanitize=thread -fno-omit-frame-pointer)
endif()

# Link the sanitizer runtime STATICALLY into executables. This avoids the
# "ASan runtime does not come first in initial library list" loader-ordering
# failure that a shared libasan hits when other libraries' initializers run
# first, without needing LD_PRELOAD.
#   * Clang static-links its compiler-rt sanitizer runtime by default; the
#     explicit flag is harmless and documents intent.
#   * GCC needs libasan.a etc., which some distros do not ship. We add the
#     -static-lib* flag ONLY when the archive actually exists; otherwise we
#     leave the shared runtime and the user preloads it (see docs) or uses
#     Clang for the sanitizer build.
set(_texkit_san_link_flags "")
function(_texkit_gcc_has_static_san lib outvar)
  execute_process(COMMAND ${CMAKE_C_COMPILER} -print-file-name=${lib}
                  OUTPUT_VARIABLE _p OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(IS_ABSOLUTE "${_p}" AND EXISTS "${_p}")
    set(${outvar} ON PARENT_SCOPE)
  else()
    set(${outvar} OFF PARENT_SCOPE)
  endif()
endfunction()
if(_texkit_san_flags)
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    if(TEXKIT_ASAN)
      _texkit_gcc_has_static_san(libasan.a _have)
      if(_have)
        list(APPEND _texkit_san_link_flags -static-libasan)
      else()
        message(STATUS "TeXkit: libasan.a not found; using shared ASan "
                "runtime (preload it or use Clang for the sanitizer build)")
      endif()
    endif()
    if(TEXKIT_TSAN)
      _texkit_gcc_has_static_san(libtsan.a _havet)
      if(_havet)
        list(APPEND _texkit_san_link_flags -static-libtsan)
      endif()
    endif()
    if(TEXKIT_UBSAN)
      _texkit_gcc_has_static_san(libubsan.a _haveu)
      if(_haveu)
        list(APPEND _texkit_san_link_flags -static-libubsan)
      endif()
    endif()
  elseif(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT APPLE)
    # Apple clang ships only the dynamic sanitizer runtime (libclang_rt.*_dynamic
    # .dylib), linked automatically by -fsanitize=*; -static-libsan is unsupported.
    list(APPEND _texkit_san_link_flags -static-libsan)
  endif()
endif()

if(_texkit_san_flags)
  message(STATUS "TeXkit sanitizers: ${_texkit_san_flags} (link: ${_texkit_san_link_flags})")
endif()

function(texkit_apply_sanitizers target)
  if(_texkit_san_flags)
    target_compile_options(${target} PRIVATE ${_texkit_san_flags})
    target_link_options(${target} PRIVATE ${_texkit_san_flags} ${_texkit_san_link_flags})
  endif()
endfunction()
