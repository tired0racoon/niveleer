# Fasteners and fits: printable threads, heat-set insert holes, nut traps, bolt
# holes and the tolerance test piece. Built in; can be switched off.
if(TARGET modeler_gen_fasteners)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../generator_plugin.cmake)
  modeler_add_generator_plugin(modeler_fasteners LIBRARIES modeler_gen_fasteners SOURCES fasteners_plugin.cpp)
endif()
