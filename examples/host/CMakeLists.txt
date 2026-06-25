# texkit-host: reusable host-side providers for a self-contained TeX viewer -
# a Tectonic-style auto-downloading bundle (input seam) and a fontconfig/FreeType
# font resolver (font seam). Heavy deps (libcurl/fontconfig/freetype) live here,
# OUT of the dependency-light core/std. Built only when those deps are present;
# the directory self-skips otherwise.
find_package(PkgConfig QUIET)
if(NOT PkgConfig_FOUND)
  message(STATUS "TeXkit: pkg-config not found - skipping examples/host")
  return()
endif()

pkg_check_modules(CURL libcurl)
pkg_check_modules(FONTCONFIG fontconfig)
pkg_check_modules(FREETYPE freetype2)
if(NOT (CURL_FOUND AND FONTCONFIG_FOUND AND FREETYPE_FOUND))
  message(STATUS "TeXkit: libcurl/fontconfig/freetype not all found - skipping examples/host")
  return()
endif()

add_library(texkit-host STATIC
  bundle_provider.cpp
  font_resolver.cpp)        # file_source.h / resource_event.h are header-only

target_include_directories(texkit-host
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/include
  PRIVATE ${CURL_INCLUDE_DIRS} ${FONTCONFIG_INCLUDE_DIRS} ${FREETYPE_INCLUDE_DIRS})
target_link_libraries(texkit-host PRIVATE
  ${CURL_LIBRARIES} ${FONTCONFIG_LIBRARIES} ${FREETYPE_LIBRARIES})
target_compile_features(texkit-host PUBLIC cxx_std_17)
if(NOT MSVC)
  target_compile_options(texkit-host PRIVATE -Wall -Wextra)  # not the -Werror set: 3rd-party headers
endif()

# Self-test: local bundle + font resolver (offline). The optional network test
# (download + cache) runs with `host_selftest --http <baseurl>`.
add_executable(host_selftest host_selftest.cpp)
target_link_libraries(host_selftest PRIVATE texkit-host)
add_test(NAME host_selftest COMMAND host_selftest)

message(STATUS "TeXkit: building examples/host (curl ${CURL_VERSION}, "
        "fontconfig ${FONTCONFIG_VERSION}, freetype ${FREETYPE_VERSION})")
