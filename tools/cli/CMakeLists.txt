# Packages add their commands as extra .cpp files here (see cli_command.h).
file(GLOB modeler_cli_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_executable(modeler_cli ${modeler_cli_sources})
set_target_properties(modeler_cli PROPERTIES OUTPUT_NAME niveleer-cli)
target_link_libraries(modeler_cli PRIVATE Modeler::features Modeler::assist Modeler::io Modeler::pluginhost)
target_compile_definitions(modeler_cli PRIVATE NIVELEER_VERSION_STRING="${PROJECT_VERSION}")
# Optional libraries of the 3D-printing packages, linked when they exist.
foreach(lib modeler_print modeler_analysis modeler_mesh modeler_gen_fasteners modeler_gen_joints modeler_gen_shapes modeler_gen_parts modeler_publish modeler_assist_settings)
  if(TARGET ${lib})
    target_link_libraries(modeler_cli PRIVATE ${lib})
  endif()
endforeach()
add_dependencies(modeler_cli modeler_formats)
# The generator plugins in the plugins folder resolve the feature library from
# the program on Linux and macOS (SDK v4 native path).
if(COMMAND modeler_enable_native_plugins)
  modeler_enable_native_plugins(modeler_cli)
endif()
