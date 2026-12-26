# Fasteners and fits: printable threads, insert holes, nut traps, bolt holes and
# the tolerance test piece, as history features with command descriptors.
add_library(modeler_gen_fasteners STATIC
  src/tables.cpp
  src/placement.cpp
  src/thread_geometry.cpp
  src/thread_feature.cpp
  src/hole_features.cpp
  src/tolerance_test.cpp
  src/commands.cpp
  src/register.cpp)
add_library(Modeler::gen_fasteners ALIAS modeler_gen_fasteners)
target_include_directories(modeler_gen_fasteners PUBLIC include PRIVATE src)
target_link_libraries(modeler_gen_fasteners PUBLIC Modeler::features)
