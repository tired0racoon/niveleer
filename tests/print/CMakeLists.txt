find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_executable(modeler_print_tests
  test_profiles.cpp
  test_layout.cpp
  test_orientation.cpp
  test_arrange.cpp
  test_estimate.cpp
  test_export.cpp
  test_slicers.cpp
  test_plan.cpp)
target_link_libraries(modeler_print_tests PRIVATE Modeler::print Modeler::features Catch2::Catch2WithMain)
target_compile_definitions(modeler_print_tests PRIVATE
  MODELER_PRINT_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/print")
catch_discover_tests(modeler_print_tests DISCOVERY_MODE PRE_TEST)
