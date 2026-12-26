# Joint generators (snap fit, dovetail, press-fit pin, living hinge,
# print-in-place hinge) and the placement helpers shared with the shapes.
find_package(OpenCASCADE CONFIG REQUIRED)

# Internal helpers, also linked by modeler_gen_shapes.
add_library(modeler_gen_support STATIC support/support.cpp)
target_include_directories(modeler_gen_support PUBLIC support)
target_link_libraries(modeler_gen_support PUBLIC Modeler::features)

add_library(modeler_gen_joints STATIC
  src/joints.cpp
  src/snap_fit.cpp
  src/dovetail.cpp
  src/press_pin.cpp
  src/living_hinge.cpp
  src/hinge.cpp)
add_library(Modeler::gen_joints ALIAS modeler_gen_joints)
target_include_directories(modeler_gen_joints PUBLIC include PRIVATE src)
target_link_libraries(modeler_gen_joints PUBLIC Modeler::features PRIVATE modeler_gen_support)
