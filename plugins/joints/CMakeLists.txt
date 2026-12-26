# Joints: snap fits, dovetails, press-fit pins, living hinges and print-in-place
# hinges. Built in; can be switched off.
if(TARGET modeler_gen_joints)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../generator_plugin.cmake)
  modeler_add_generator_plugin(modeler_joints LIBRARIES modeler_gen_joints SOURCES joints_plugin.cpp)
endif()
