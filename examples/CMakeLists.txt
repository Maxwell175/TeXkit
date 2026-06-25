# Reference embedding hosts.

# C++ draw-backend host: uses the facade; core only.
add_executable(example_draw example_draw.cpp)
target_link_libraries(example_draw PRIVATE texkit-core)
texkit_harden(example_draw)

# Fully in-memory host: needs the texkit-std in-memory provider.
if(TARGET texkit-std)
  add_executable(example_inmemory example_inmemory.c)
  target_link_libraries(example_inmemory PRIVATE texkit-std)
  texkit_harden(example_inmemory)

  # Lambda-first C++ host: Builder + lambdas + MemoryFiles RAII (texkit-std).
  add_executable(example_lambda example_lambda.cpp)
  target_link_libraries(example_lambda PRIVATE texkit-std)
  texkit_harden(example_lambda)

  # Reusable host providers (auto-downloading bundle + font resolver). Self-skips
  # if libcurl/fontconfig/freetype are not all present. Built before qt so the
  # viewer can link texkit-host.
  add_subdirectory(host)

  # Sample Qt host: overrides rendering (draw seam) -> QPainter canvas. The
  # subdirectory self-skips when Qt6 is not installed.
  add_subdirectory(qt)
endif()
