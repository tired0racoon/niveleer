add_library(modeler_features STATIC
  src/model.cpp
  src/builtin_features.cpp
  src/solid_features.cpp
  src/surface_features.cpp)
add_library(Modeler::features ALIAS modeler_features)
target_include_directories(modeler_features PUBLIC include)
target_link_libraries(modeler_features PUBLIC Modeler::core Modeler::kernel Modeler::sketch)
