add_executable(modeler_gen_fasteners_tests
  test_tables.cpp
  test_holes.cpp
  test_threads.cpp
  test_tolerance.cpp
  test_commands.cpp)
target_link_libraries(modeler_gen_fasteners_tests PRIVATE Modeler::gen_fasteners Catch2::Catch2WithMain)
catch_discover_tests(modeler_gen_fasteners_tests DISCOVERY_MODE PRE_TEST)
