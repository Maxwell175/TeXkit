# TeXkitInstall.cmake - install/export rules that turn a build tree into a
# relocatable SDK plus a runnable example-apps bundle. Included from the root
# CMakeLists AFTER the targets are defined.
#
# Two install COMPONENTs, so CI (or `cmake --install`) can split them:
#   * sdk      - headers + a SINGLE bundled static archive (libtexkit.a holding
#                texkit-core + texkit-std + the whole XeTeX engine) +
#                TeXkitConfig.cmake. Everything a downstream project needs for
#                find_package(TeXkit); links with no --start-group gymnastics.
#   * examples - the built reference host executables + sample documents.
#
# Layout (relocatable; TeXkitConfig.cmake resolves paths relative to itself):
#   <prefix>/include/texkit/*.h,*.hpp
#   <prefix>/lib/libtexkit.a                     (core + std + engine, merged)
#   <prefix>/lib/cmake/TeXkit/TeXkitConfig*.cmake
#   <prefix>/bin/<example apps>                  (examples component)
#   <prefix>/share/texkit/samples/*.tex          (examples component)

include(CMakePackageConfigHelpers)

# Fixed, predictable dirs (not GNUInstallDirs) so the relocatable config's
# "${PACKAGE_PREFIX_DIR}/lib/..." paths always match where files land.
set(TEXKIT_INSTALL_LIBDIR     lib)
set(TEXKIT_INSTALL_INCLUDEDIR include)
set(TEXKIT_INSTALL_BINDIR     bin)
set(TEXKIT_INSTALL_CMAKEDIR   lib/cmake/TeXkit)

# ---- The bundled SDK archive: core + std + engine, merged into one. ----------
# scripts/merge-sdk-archive.sh ar-packs the texkit archives and every engine
# object/archive into one indexed static library, dropping the stock objects the
# TLS-aware reent objects replace. Built as part of `all` so a normal build
# produces it and `cmake --install` can ship it.
set(TEXKIT_SDK_ARCHIVE "${CMAKE_BINARY_DIR}/libtexkit.a")
set(_tk_merge_deps texkit-core texkit-engine-objects)
if(TARGET texkit-std)
  set(_tk_std_archive "$<TARGET_FILE:texkit-std>")
  list(APPEND _tk_merge_deps texkit-std)
else()
  set(_tk_std_archive "$<TARGET_FILE:texkit-core>")   # core-only build: no std layer
endif()
add_custom_command(
  OUTPUT "${TEXKIT_SDK_ARCHIVE}"
  COMMAND sh "${CMAKE_SOURCE_DIR}/scripts/merge-sdk-archive.sh"
          "$<TARGET_FILE:texkit-core>" "${_tk_std_archive}" "${TEXKIT_SDK_ARCHIVE}"
  DEPENDS ${_tk_merge_deps} "${CMAKE_SOURCE_DIR}/scripts/merge-sdk-archive.sh"
  COMMENT "Merging the TeXkit SDK archive (core + std + engine -> libtexkit.a)"
  VERBATIM)
add_custom_target(texkit-sdk-archive ALL DEPENDS "${TEXKIT_SDK_ARCHIVE}")

# ---- SDK: public headers + the bundled archive + the package config. ---------
install(DIRECTORY "${CMAKE_SOURCE_DIR}/include/texkit"
        DESTINATION "${TEXKIT_INSTALL_INCLUDEDIR}"
        COMPONENT sdk
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")

install(FILES "${TEXKIT_SDK_ARCHIVE}"
        DESTINATION "${TEXKIT_INSTALL_LIBDIR}" COMPONENT sdk)

configure_package_config_file(
    "${CMAKE_SOURCE_DIR}/cmake/TeXkitConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/TeXkitConfig.cmake"
    INSTALL_DESTINATION "${TEXKIT_INSTALL_CMAKEDIR}"
    NO_SET_AND_CHECK_MACRO)
write_basic_package_version_file(
    "${CMAKE_BINARY_DIR}/TeXkitConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_BINARY_DIR}/TeXkitConfig.cmake"
    "${CMAKE_BINARY_DIR}/TeXkitConfigVersion.cmake"
  DESTINATION "${TEXKIT_INSTALL_CMAKEDIR}" COMPONENT sdk)

# A self-documenting README at the SDK root (how to find_package + link).
install(FILES "${CMAKE_SOURCE_DIR}/docs/USING_TEXKIT_SDK.md"
        DESTINATION "." COMPONENT sdk RENAME README.md)

# ---- Examples: the built reference host apps + sample documents. -------------
# Each self-skips when its deps are absent (qt/host), so guard on TARGET.
foreach(_ex example_draw example_inmemory example_lambda example_qt_canvas host_selftest)
  if(TARGET ${_ex})
    install(TARGETS ${_ex}
            RUNTIME DESTINATION "${TEXKIT_INSTALL_BINDIR}" COMPONENT examples)
  endif()
endforeach()
if(EXISTS "${CMAKE_SOURCE_DIR}/samples")
  install(DIRECTORY "${CMAKE_SOURCE_DIR}/samples/"
          DESTINATION share/texkit/samples COMPONENT examples
          FILES_MATCHING PATTERN "*.tex")
endif()
install(FILES "${CMAKE_SOURCE_DIR}/examples/qt/README.md"
        DESTINATION share/texkit COMPONENT examples RENAME EXAMPLES.md)

message(STATUS "TeXkit: install rules ready (components: sdk, examples)")
