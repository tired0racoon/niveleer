# AI assistance: catalogue, batch edits, selectors, pictures, MCP, live link.
add_executable(modeler_assist_tests test_assist.cpp test_client_context.cpp)
target_link_libraries(modeler_assist_tests PRIVATE Modeler::assist Catch2::Catch2WithMain)
# The packages' feature types and descriptors, to check that each is described.
foreach(lib modeler_analysis modeler_mesh modeler_gen_fasteners modeler_gen_joints modeler_gen_shapes modeler_gen_parts)
  if(TARGET ${lib})
    target_link_libraries(modeler_assist_tests PRIVATE ${lib})
    string(TOUPPER ${lib} _def)
    target_compile_definitions(modeler_assist_tests PRIVATE HAVE_${_def})
  endif()
endforeach()
catch_discover_tests(modeler_assist_tests DISCOVERY_MODE PRE_TEST)
