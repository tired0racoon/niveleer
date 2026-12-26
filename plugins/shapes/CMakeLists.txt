# Shapes: magnet and bearing pockets, boxes with lids, vent grilles, knurling,
# gears, text and Gridfinity. Built in; can be switched off.
if(TARGET modeler_gen_shapes)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../generator_plugin.cmake)
  modeler_add_generator_plugin(modeler_shapes LIBRARIES modeler_gen_shapes SOURCES shapes_plugin.cpp)
endif()
