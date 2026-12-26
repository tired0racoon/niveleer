# Mesh tools and textures: mesh booleans, lithophanes, reliefs, splitting with
# connectors, surface textures and colours. Built in; can be switched off.
if(TARGET modeler_mesh)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../generator_plugin.cmake)
  modeler_add_generator_plugin(modeler_textures LIBRARIES modeler_mesh SOURCES textures_plugin.cpp)
endif()
