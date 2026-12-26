# Public plugin SDK: header-only, no third-party dependencies, so plugins
# can be built without OpenCascade or Qt. (native.h, for history features,
# is the exception: it needs the feature library, see modeler_add_native_plugin.)
add_library(modeler_sdk INTERFACE)
add_library(Modeler::sdk ALIAS modeler_sdk)
target_include_directories(modeler_sdk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(modeler_sdk INTERFACE cxx_std_20)

# Helper for bundled and third-party plugins. Optional OUTPUT_DIRECTORY <dir>
# puts the module somewhere else than the plugins folder (test fixtures).
function(modeler_add_plugin target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "OUTPUT_DIRECTORY" "")
  set(out ${MODELER_PLUGIN_OUTPUT_DIR})
  if(arg_OUTPUT_DIRECTORY)
    set(out ${arg_OUTPUT_DIRECTORY})
  endif()
  add_library(${target} MODULE ${arg_UNPARSED_ARGUMENTS})
  target_link_libraries(${target} PRIVATE Modeler::sdk)
  set_target_properties(${target} PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${out}
    RUNTIME_OUTPUT_DIRECTORY ${out}
    CXX_VISIBILITY_PRESET hidden)
  if(APPLE)
    set_target_properties(${target} PROPERTIES SUFFIX ".dylib")  # what the plugin manager looks for
  endif()
endfunction()

# A plugin that adds history features (SDK 4 native path, modeler/sdk/native.h).
# It must be built with the host's toolchain (PluginInfo::toolchain).
#  - Windows: the feature library is linked into the plugin; OpenCascade comes
#    from the host's DLLs, so geometry objects are shared with the host.
#  - Linux and macOS: the plugin is compiled against the headers only and uses
#    the host's own copy of the feature library and OpenCascade, resolved from
#    the host executable when it loads (one copy of every type in the process).
#    The host executable calls modeler_enable_native_plugins().
function(modeler_add_native_plugin target)
  modeler_add_plugin(${target} ${ARGN})
  if(WIN32)
    target_link_libraries(${target} PRIVATE Modeler::features)
  else()
    foreach(lib modeler_features modeler_sketch modeler_kernel modeler_core)
      target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:${lib},INTERFACE_INCLUDE_DIRECTORIES>)
      target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:${lib},INTERFACE_COMPILE_DEFINITIONS>)
    endforeach()
    find_package(nlohmann_json CONFIG REQUIRED)
    find_package(OpenCASCADE CONFIG REQUIRED)
    target_link_libraries(${target} PRIVATE nlohmann_json::nlohmann_json)
    target_include_directories(${target} PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    if(APPLE)
      target_link_options(${target} PRIVATE -undefined dynamic_lookup)
    endif()
  endif()
endfunction()

# Makes an executable able to host native plugins: on Linux and macOS it exports
# its symbols, so a plugin resolves the feature library and OpenCascade from it.
# A plugin can only call what the executable links (the libraries are static).
# Nothing to do on Windows.
function(modeler_enable_native_plugins target)
  if(NOT WIN32)
    set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
  endif()
endfunction()
