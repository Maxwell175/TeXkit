# TeXkit viewer: a self-contained Qt document viewer that overrides the engine's
# rendering (draw seam -> QPainter), auto-downloads inputs/packages from a bundle
# (texkit-host), and resolves fonts via fontconfig. Built only when Qt6 Widgets
# AND the host providers (texkit-host: curl/fontconfig/freetype) are available.
find_package(Qt6 COMPONENTS Core Gui Widgets Concurrent QUIET)
if(NOT Qt6_FOUND)
  message(STATUS "TeXkit: Qt6 (Widgets) not found - skipping examples/qt")
  return()
endif()
if(NOT TARGET texkit-host)
  message(STATUS "TeXkit: texkit-host not built (curl/fontconfig/freetype) - skipping examples/qt")
  return()
endif()

set(CMAKE_AUTOMOC ON)

add_executable(example_qt_canvas
  main.cpp
  viewer_window.cpp
  texcanvas.cpp)            # texscene.hpp / engine_run.h are header-only

target_include_directories(example_qt_canvas PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# texkit-core is the real hooked engine, so the viewer typesets real documents.
# TEXKIT_VIEWER_REAL switches applyFonts to the engine's exact font files +
# native-glyph rendering (see viewer_window.cpp / texcanvas.cpp).
target_link_libraries(example_qt_canvas PRIVATE
  texkit-core texkit-host
  Qt6::Widgets Qt6::Gui Qt6::Concurrent)
target_compile_definitions(example_qt_canvas PRIVATE TEXKIT_VIEWER_REAL)
# Qt6 ships protected-visibility symbols; non-PIC refs trigger copy-reloc errors,
# so compile -fPIC. (-no-pie is propagated by texkit::engine-real.)
target_compile_options(example_qt_canvas PRIVATE -fPIC)
target_compile_features(example_qt_canvas PRIVATE cxx_std_17)

# Qt's signals/slots syntax #defines `emit`, which collides with the
# `texkit_log_sink::emit` / texkit::LogSink::emit field+method.
target_compile_definitions(example_qt_canvas PRIVATE QT_NO_KEYWORDS)

# Not run through texkit_harden(): Qt/moc + 3rd-party headers do not pass the
# -Wconversion/-Wshadow/-Werror set. First-party code still builds -Wall -Wextra.
if(NOT MSVC)
  target_compile_options(example_qt_canvas PRIVATE -Wall -Wextra)
endif()

message(STATUS "TeXkit: building examples/qt viewer (Qt ${Qt6_VERSION})")
