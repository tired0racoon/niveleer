find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_executable(modeler_publish_tests
  test_license.cpp
  test_targets.cpp
  test_metadata.cpp
  test_package.cpp)
target_link_libraries(modeler_publish_tests PRIVATE Modeler::publish Modeler::features Catch2::Catch2WithMain)
target_include_directories(modeler_publish_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(modeler_publish_tests PRIVATE
  MODELER_PUBLISH_TARGET_DIR="${PROJECT_SOURCE_DIR}/resources/publish/targets")
# Fastener and standard-part features for the parts-list tests.
if(TARGET modeler_gen_fasteners)
  target_link_libraries(modeler_publish_tests PRIVATE modeler_gen_fasteners)
  target_compile_definitions(modeler_publish_tests PRIVATE PUBLISH_TEST_FASTENERS=1)
endif()
if(TARGET modeler_gen_parts)
  target_link_libraries(modeler_publish_tests PRIVATE modeler_gen_parts)
  target_compile_definitions(modeler_publish_tests PRIVATE PUBLISH_TEST_PARTS=1)
endif()
catch_discover_tests(modeler_publish_tests DISCOVERY_MODE PRE_TEST)

# The command line: "publish build" exits with 2 when the report has errors
# (as "publish check" does) and still writes the files.
if(TARGET modeler_cli)
  add_test(NAME publish_cli_build_exit_code
           COMMAND ${CMAKE_COMMAND}
                   -DCLI=$<TARGET_FILE:modeler_cli>
                   -DDESIGN=${PROJECT_SOURCE_DIR}/examples/regression/bracket.json
                   -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli_build_exit
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_build_exit.cmake)
  set_tests_properties(publish_cli_build_exit_code PROPERTIES LABELS publish)
endif()
