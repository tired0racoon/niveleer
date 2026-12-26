add_executable(modeler_cli main.cpp)
set_target_properties(modeler_cli PROPERTIES OUTPUT_NAME niveleer-cli)
target_link_libraries(modeler_cli PRIVATE Modeler::features Modeler::io Modeler::pluginhost)
add_dependencies(modeler_cli modeler_formats)
