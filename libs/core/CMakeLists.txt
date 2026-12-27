find_package(nlohmann_json CONFIG REQUIRED)

add_library(modeler_core STATIC
  src/quantity.cpp
  src/expression.cpp
  src/parameters.cpp
  src/document.cpp
  src/number_text.cpp)
add_library(Modeler::core ALIAS modeler_core)
target_include_directories(modeler_core PUBLIC include)
target_link_libraries(modeler_core PUBLIC nlohmann_json::nlohmann_json)
