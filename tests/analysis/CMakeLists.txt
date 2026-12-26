# Print analyzer tests.
if(TARGET modeler_analysis)
  add_executable(modeler_analysis_tests
    test_mesh.cpp
    test_checks.cpp
    test_repairs.cpp
    test_designs.cpp)
  target_link_libraries(modeler_analysis_tests PRIVATE Modeler::analysis Modeler::io Catch2::Catch2WithMain)
  target_compile_definitions(modeler_analysis_tests PRIVATE
    MODELER_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
  catch_discover_tests(modeler_analysis_tests DISCOVERY_MODE PRE_TEST)
endif()
