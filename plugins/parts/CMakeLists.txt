# Parts: purchased standard parts (screws, nuts, bearings, profiles, motors,
# rails) as bodies. Built in; can be switched off.
if(TARGET modeler_gen_parts)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../generator_plugin.cmake)
  modeler_add_generator_plugin(modeler_parts LIBRARIES modeler_gen_parts SOURCES parts_plugin.cpp)
endif()
