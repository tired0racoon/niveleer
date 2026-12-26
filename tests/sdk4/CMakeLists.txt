# SDK v4: plugin features, commands, mesh processors, slicers and checks, and
# designs that open without the plugin they use. The fixture plugins are built
# into a test-only folder, never into the real plugins folder.
set(sdk4_plugin_dir ${CMAKE_BINARY_DIR}/test_plugins/sdk4)

modeler_add_native_plugin(modeler_test_sdk4_native native_plugin.cpp OUTPUT_DIRECTORY ${sdk4_plugin_dir})
modeler_add_native_plugin(modeler_test_sdk4_mismatch mismatch_plugin.cpp OUTPUT_DIRECTORY ${sdk4_plugin_dir})
modeler_add_plugin(modeler_test_sdk4_v3 v3_plugin.cpp OUTPUT_DIRECTORY ${sdk4_plugin_dir})

add_executable(modeler_sdk4_tests test_sdk4.cpp)
target_link_libraries(modeler_sdk4_tests PRIVATE
  Modeler::features Modeler::io Modeler::pluginhost Catch2::Catch2WithMain)
target_compile_definitions(modeler_sdk4_tests PRIVATE
  MODELER_SDK4_NATIVE_PLUGIN="$<TARGET_FILE:modeler_test_sdk4_native>"
  MODELER_SDK4_MISMATCH_PLUGIN="$<TARGET_FILE:modeler_test_sdk4_mismatch>"
  MODELER_SDK4_V3_PLUGIN="$<TARGET_FILE:modeler_test_sdk4_v3>"
  MODELER_PLUGIN_DIR="${MODELER_PLUGIN_OUTPUT_DIR}"
  MODELER_BAD_PLUGIN="$<TARGET_FILE:modeler_test_bad_plugin>")
add_dependencies(modeler_sdk4_tests modeler_test_sdk4_native modeler_test_sdk4_mismatch modeler_test_sdk4_v3
                 modeler_test_bad_plugin modeler_formats modeler_render)
modeler_enable_native_plugins(modeler_sdk4_tests)
catch_discover_tests(modeler_sdk4_tests DISCOVERY_MODE PRE_TEST)
