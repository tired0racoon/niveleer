add_executable(modeler_gen_parts_tests test_parts.cpp)
target_link_libraries(modeler_gen_parts_tests PRIVATE Modeler::gen_parts Modeler::gen_shapes Modeler::gen_fasteners Modeler::features Catch2::Catch2WithMain)
catch_discover_tests(modeler_gen_parts_tests DISCOVERY_MODE PRE_TEST)
