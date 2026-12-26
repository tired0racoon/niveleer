find_package(Eigen3 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(modeler_sketch STATIC
  src/sketch.cpp
  src/solver.cpp
  src/shapes.cpp
  src/edit.cpp)
add_library(Modeler::sketch ALIAS modeler_sketch)
target_include_directories(modeler_sketch PUBLIC include)
target_link_libraries(modeler_sketch PUBLIC Modeler::kernel PRIVATE Eigen3::Eigen)
target_link_libraries(modeler_sketch PUBLIC nlohmann_json::nlohmann_json)
