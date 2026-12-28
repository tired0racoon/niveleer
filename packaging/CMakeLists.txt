# Installation layout and the release packages.
#
#   cmake --install build/<preset> --prefix <folder>        -> a portable Niveleer folder
#   scripts\package.bat              (Windows) -> build\windows-msvc\installer\Niveleer-<version>-setup.exe
#   scripts/package-linux.sh         (Linux)   -> build/linux-release/dist: .deb, AppImage, .tar.gz
#   scripts/package-macos.sh         (macOS)   -> build/macos-release/dist: .dmg
#
# Windows layout (everything the app needs, nothing from the build):
#   niveleer.exe, niveleer-cli.exe, the DLLs they and the plugins load
#   plugins\           built-in plugins (formats, render, fasteners, joints, shapes, textures)
#   platforms\, styles\ Qt plugins
#   examples\          sample designs
#   licenses\          license texts of Niveleer and of every bundled component
# Linux layout (installed to /opt/niveleer by the .deb): the same, with the shared
# libraries in lib/ (RPATH $ORIGIN/lib).
# macOS layout: Niveleer.app with the executables and plugins/, platforms/ in
# Contents/MacOS, the libraries in Contents/Frameworks, examples and licenses in
# Contents/Resources.

if(NOT TARGET modeler_app)
  return()
endif()

if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)  # normalize paths before matching the exclude patterns
endif()

set(NIVELEER_VCPKG_ROOT "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")

set(_builtin_plugins modeler_formats modeler_render)
foreach(_p modeler_fasteners modeler_joints modeler_shapes modeler_parts modeler_textures)
  if(TARGET ${_p})
    list(APPEND _builtin_plugins ${_p})
  endif()
endforeach()

if(NOT WIN32)
  if(APPLE)
    set(_bin "Niveleer.app/Contents/MacOS")
    set(_lib "Niveleer.app/Contents/Frameworks")
    set(_data "Niveleer.app/Contents/Resources")
    set_target_properties(modeler_app modeler_cli PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
    set_target_properties(${_builtin_plugins} PROPERTIES INSTALL_RPATH "@loader_path/../../Frameworks")
    set(_qt_platform Qt6::QCocoaIntegrationPlugin)
    set(_qt_style Qt6::QMacStylePlugin)
  else()
    set(_bin ".")
    set(_lib "lib")
    set(_data ".")
    set_target_properties(modeler_app modeler_cli PROPERTIES INSTALL_RPATH "\$ORIGIN/lib")
    set_target_properties(${_builtin_plugins} PROPERTIES INSTALL_RPATH "\$ORIGIN/../lib")
    set(_qt_platform Qt6::QXcbIntegrationPlugin)
    set(_qt_style "")
  endif()

  install(TARGETS modeler_app modeler_cli
    RUNTIME_DEPENDENCY_SET niveleer_runtime
    BUNDLE DESTINATION . COMPONENT app
    RUNTIME DESTINATION "${_bin}" COMPONENT app)
  install(TARGETS ${_builtin_plugins}
    RUNTIME_DEPENDENCY_SET niveleer_runtime
    LIBRARY DESTINATION "${_bin}/plugins" COMPONENT app)

  # Qt loads its platform (and on macOS style) plugin from folders next to the executable.
  find_package(Qt6 REQUIRED COMPONENTS Gui Widgets)
  install(IMPORTED_RUNTIME_ARTIFACTS ${_qt_platform}
    RUNTIME_DEPENDENCY_SET niveleer_runtime
    LIBRARY DESTINATION "${_bin}/platforms" COMPONENT app)
  if(_qt_style AND TARGET ${_qt_style})
    install(IMPORTED_RUNTIME_ARTIFACTS ${_qt_style}
      RUNTIME_DEPENDENCY_SET niveleer_runtime
      LIBRARY DESTINATION "${_bin}/styles" COMPONENT app)
  endif()

  # The shared libraries that come from vcpkg; the system provides the rest
  # (C and C++ runtime, OpenGL, X11/XCB, fontconfig's config, Cocoa).
  install(RUNTIME_DEPENDENCY_SET niveleer_runtime
    DESTINATION "${_lib}" COMPONENT app
    POST_INCLUDE_REGEXES "^${NIVELEER_VCPKG_ROOT}/lib/"
    POST_EXCLUDE_REGEXES ".*"
    DIRECTORIES "${NIVELEER_VCPKG_ROOT}/lib")

  install(FILES "${PROJECT_SOURCE_DIR}/examples/plate.json" DESTINATION "${_data}/examples" COMPONENT app)
  foreach(demo teapot teapot2 teapot3)
    install(FILES "${PROJECT_SOURCE_DIR}/examples/${demo}/${demo}.mdl" DESTINATION "${_data}/examples" COMPONENT app)
  endforeach()
  install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION "${_data}/licenses" RENAME Niveleer-LICENSE.txt COMPONENT app)
  install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md" DESTINATION "${_data}/licenses" COMPONENT app)
  install(FILES "${PROJECT_SOURCE_DIR}/third_party/libvterm/LICENSE" DESTINATION "${_data}/licenses" RENAME libvterm-LICENSE.txt COMPONENT app)
  file(GLOB _copyrights "${NIVELEER_VCPKG_ROOT}/share/*/copyright")
  foreach(_file IN LISTS _copyrights)
    get_filename_component(_port_dir "${_file}" DIRECTORY)
    get_filename_component(_port "${_port_dir}" NAME)
    if(NOT _port MATCHES "^(vcpkg-|catch2$)")
      install(FILES "${_file}" DESTINATION "${_data}/licenses" RENAME "${_port}.txt" COMPONENT app)
    endif()
  endforeach()
  return()
endif()

# ----- Windows -----

install(TARGETS modeler_app modeler_cli
  RUNTIME_DEPENDENCY_SET niveleer_runtime
  RUNTIME DESTINATION . COMPONENT app)
# The build copies the plugins' DLLs next to them as well: a separate set, so the
# two copies of a DLL do not conflict. Both sets go next to niveleer.exe, where
# plugins find them (LOAD_LIBRARY_SEARCH_DEFAULT_DIRS).
install(TARGETS ${_builtin_plugins}
  RUNTIME_DEPENDENCY_SET niveleer_plugin_runtime
  LIBRARY DESTINATION plugins COMPONENT app
  RUNTIME DESTINATION plugins COMPONENT app)

# Every DLL they load, except the ones Windows provides.
foreach(_set niveleer_runtime niveleer_plugin_runtime)
  install(RUNTIME_DEPENDENCY_SET ${_set}
    DESTINATION . COMPONENT app
    PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
    POST_EXCLUDE_REGEXES "/[Ss]ystem32/" "/[Ss]ys[Ww][Oo][Ww]64/"
    DIRECTORIES "${NIVELEER_VCPKG_ROOT}/bin")
endforeach()

# The Microsoft C++ runtime, next to the executables (no separate redistributable).
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT app)
set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)  # part of Windows 10 and later
include(InstallRequiredSystemLibraries)

# Qt loads these from folders next to the executable.
find_package(Qt6 REQUIRED COMPONENTS Core)  # its imported targets are local to app/
get_target_property(_qt_core_dll Qt6::Core IMPORTED_LOCATION_RELEASE)
get_filename_component(_qt_bin "${_qt_core_dll}" DIRECTORY)
install(FILES "${_qt_bin}/../Qt6/plugins/platforms/qwindows.dll" DESTINATION platforms COMPONENT app)
install(FILES "${_qt_bin}/../Qt6/plugins/styles/qmodernwindowsstyle.dll" DESTINATION styles COMPONENT app)

# Sample designs.
install(FILES "${PROJECT_SOURCE_DIR}/examples/plate.json" DESTINATION examples COMPONENT app)
foreach(demo teapot teapot2 teapot3)
  install(FILES "${PROJECT_SOURCE_DIR}/examples/${demo}/${demo}.mdl" DESTINATION examples COMPONENT app)
endforeach()

# License texts: Niveleer, the list of components, and each component's own
# license as vcpkg recorded it (LGPL components must ship theirs).
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME Niveleer-LICENSE.txt COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md" DESTINATION licenses COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/libvterm/LICENSE" DESTINATION licenses RENAME libvterm-LICENSE.txt COMPONENT app)
file(GLOB _copyrights "${NIVELEER_VCPKG_ROOT}/share/*/copyright")
foreach(_file IN LISTS _copyrights)
  get_filename_component(_port_dir "${_file}" DIRECTORY)
  get_filename_component(_port "${_port_dir}" NAME)
  if(NOT _port MATCHES "^(vcpkg-|catch2$)")  # build helpers and test-only ports are not shipped
    install(FILES "${_file}" DESTINATION licenses RENAME "${_port}.txt" COMPONENT app)
  endif()
endforeach()

# The Inno Setup script, with the version and paths filled in.
set(NIVELEER_STAGE_DIR "${CMAKE_BINARY_DIR}/stage")
set(NIVELEER_INSTALLER_DIR "${CMAKE_BINARY_DIR}/installer")
file(TO_NATIVE_PATH "${NIVELEER_STAGE_DIR}" NIVELEER_STAGE_DIR_NATIVE)
file(TO_NATIVE_PATH "${NIVELEER_INSTALLER_DIR}" NIVELEER_INSTALLER_DIR_NATIVE)
file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}" NIVELEER_SOURCE_DIR_NATIVE)
configure_file(windows/niveleer.iss.in "${CMAKE_BINARY_DIR}/packaging/niveleer.iss" @ONLY)
