# Purchased standard parts as bodies: screws, nuts, washers, heat-set inserts,
# ball and linear bearings, T-slot profiles, stepper motors and linear rails,
# with a description for bills of materials (parts.h: describe()).
find_package(OpenCASCADE CONFIG REQUIRED)

add_library(modeler_gen_parts STATIC
  src/tables.cpp
  src/common.cpp
  src/fastener_parts.cpp
  src/motion_parts.cpp
  src/hole_seat.cpp
  src/pulley_bracket.cpp)
add_library(Modeler::gen_parts ALIAS modeler_gen_parts)
target_include_directories(modeler_gen_parts PUBLIC include PRIVATE src)
# The bearing table comes from the shapes package and the insert lengths from
# the fasteners package, so parts fit the pockets and holes made for them.
target_link_libraries(modeler_gen_parts PUBLIC Modeler::features
  PRIVATE modeler_gen_support modeler_gen_shapes modeler_gen_fasteners)
