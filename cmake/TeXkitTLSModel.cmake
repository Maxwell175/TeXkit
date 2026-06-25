# TeXkitTLSModel.cmake — pin the thread-local-storage model for the engine context pointer.
#
# Per plan §1.6: the cost of reaching `xetex_tls_ctx` depends entirely on the TLS model.
#   * local-exec / initial-exec  -> a single %fs-relative load (cheap). Correct when the engine lives in
#     the executable or a library the host links directly.
#   * global-dynamic             -> routes through __tls_get_addr (notably slower). This is what you get,
#     by default, when the engine is inside a dlopen'd shared object.
# We choose deliberately and pin it with -ftls-model= rather than leaving it to the linker's default.
#
# Default rationale: TeXkit-core is intended to be linked directly by the host (static archive or a
# directly-linked .so), so initial-exec is the right default — it is the fastest model that still works
# for a directly-linked shared library (local-exec only works inside the final executable). A host that
# truly dlopen's the engine should set TEXKIT_TLS_MODEL=global-dynamic.
#
# Usage:
#   include(TeXkitTLSModel)
#   texkit_apply_tls_model(<target>)

set(TEXKIT_TLS_MODEL "initial-exec" CACHE STRING
    "TLS model for xetex_tls_ctx: local-exec | initial-exec | global-dynamic")
set_property(CACHE TEXKIT_TLS_MODEL PROPERTY STRINGS
    local-exec initial-exec global-dynamic)

include(CheckCCompilerFlag)
set(_texkit_tls_flag "-ftls-model=${TEXKIT_TLS_MODEL}")
check_c_compiler_flag("${_texkit_tls_flag}" TEXKIT_HAVE_TLS_MODEL_FLAG)

function(texkit_apply_tls_model target)
  if(TEXKIT_HAVE_TLS_MODEL_FLAG)
    target_compile_options(${target} PRIVATE ${_texkit_tls_flag})
  else()
    message(STATUS "TeXkit: compiler does not accept ${_texkit_tls_flag}; using default TLS model")
  endif()
endfunction()

message(STATUS "TeXkit TLS model: ${TEXKIT_TLS_MODEL}")
