# texkit-std: Layer-4 OPT-IN default seam implementations.
# This is where policy and (eventually) heavyweight external dependencies live.
# Today it links only the C runtime; a kpathsea file resolver and a platform
# font resolver would be added here behind their own find_package guards, never
# pulling those deps into texkit-core.

add_library(texkit-std
  std_log_stdio.c
  std_shell_system.c
  std_font_null.c
  std_io_memory.c
  std_io_posix.c
)
add_library(texkit::std ALIAS texkit-std)

target_link_libraries(texkit-std PUBLIC texkit-core)

set_target_properties(texkit-std PROPERTIES
  C_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
  POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(texkit-std PRIVATE TEXKIT_BUILD)
if(NOT BUILD_SHARED_LIBS)
  target_compile_definitions(texkit-std PUBLIC TEXKIT_STATIC)
endif()

texkit_harden(texkit-std)
