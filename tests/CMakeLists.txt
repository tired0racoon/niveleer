find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_executable(modeler_core_tests
  core/test_expression.cpp
  core/test_document.cpp
  core/test_number_text.cpp)
target_link_libraries(modeler_core_tests PRIVATE Modeler::core Catch2::Catch2WithMain)
catch_discover_tests(modeler_core_tests)

if(TARGET modeler_features)
  # Fixture plugin with a wrong SDK version; kept out of the real plugins folder.
  add_library(modeler_test_bad_plugin MODULE plugins/bad_version_plugin.cpp)
  target_link_libraries(modeler_test_bad_plugin PRIVATE Modeler::sdk)
  set_target_properties(modeler_test_bad_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_plugins
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_plugins)

  add_executable(modeler_geometry_tests
    geometry/test_kernel.cpp
    geometry/test_features.cpp
    geometry/test_plugins.cpp
    geometry/test_plugin_manager.cpp
    geometry/test_sketch.cpp
    geometry/test_sketch_edit.cpp
    geometry/test_history.cpp
    geometry/test_regression.cpp
    geometry/test_surfaces.cpp
    geometry/test_construction.cpp
    geometry/test_project.cpp)
  target_link_libraries(modeler_geometry_tests PRIVATE
    Modeler::features Modeler::io Modeler::pluginhost Catch2::Catch2WithMain)
  target_compile_definitions(modeler_geometry_tests PRIVATE
    MODELER_PLUGIN_DIR="${MODELER_PLUGIN_OUTPUT_DIR}"
    MODELER_BAD_PLUGIN="$<TARGET_FILE:modeler_test_bad_plugin>"
    MODELER_PLUGIN_EXT="$<IF:$<PLATFORM_ID:Windows>,.dll,$<IF:$<PLATFORM_ID:Darwin>,.dylib,.so>>"
    MODELER_REGRESSION_DIR="${PROJECT_SOURCE_DIR}/examples/regression")
  add_dependencies(modeler_geometry_tests modeler_formats modeler_render modeler_test_bad_plugin)
  catch_discover_tests(modeler_geometry_tests DISCOVERY_MODE PRE_TEST)
endif()

# Test suites of the 3D-printing packages: each folder has its own CMakeLists.txt
# with its own test executable, so packages never edit this file.
foreach(suite print analysis mesh generators sdk4 assist publish terminal)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${suite}/CMakeLists.txt)
    add_subdirectory(${suite})
  endif()
endforeach()
