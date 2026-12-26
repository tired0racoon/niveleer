# Print analyzer: checks, heat maps and repair features (headless).
find_package(nlohmann_json CONFIG REQUIRED)

add_library(modeler_analysis STATIC
  src/framework.cpp
  src/mesh.cpp
  src/geometry.cpp
  src/checks_mesh.cpp
  src/checks_brep.cpp
  src/repair_features.cpp)
add_library(Modeler::analysis ALIAS modeler_analysis)
target_include_directories(modeler_analysis PUBLIC include)
target_link_libraries(modeler_analysis PUBLIC Modeler::features Modeler::kernel nlohmann_json::nlohmann_json)
