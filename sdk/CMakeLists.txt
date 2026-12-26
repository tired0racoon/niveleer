# Public plugin SDK: header-only, no third-party dependencies, so plugins
# can be built without OpenCascade or Qt.
add_library(modeler_sdk INTERFACE)
add_library(Modeler::sdk ALIAS modeler_sdk)
target_include_directories(modeler_sdk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(modeler_sdk INTERFACE cxx_std_20)

# Helper for bundled and third-party plugins.
function(modeler_add_plugin target)
  add_library(${target} MODULE ${ARGN})
  target_link_libraries(${target} PRIVATE Modeler::sdk)
  set_target_properties(${target} PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${MODELER_PLUGIN_OUTPUT_DIR}
    RUNTIME_OUTPUT_DIRECTORY ${MODELER_PLUGIN_OUTPUT_DIR}
    CXX_VISIBILITY_PRESET hidden)
  if(APPLE)
    set_target_properties(${target} PROPERTIES SUFFIX ".dylib")  # what the plugin manager looks for
  endif()
endfunction()
