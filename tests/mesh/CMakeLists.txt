# Tests of the mesh library (P5).
if(TARGET modeler_mesh)
  add_executable(modeler_mesh_tests
    test_trimesh.cpp
    test_boolean.cpp
    test_texture.cpp
    test_heightmap.cpp
    test_features.cpp)
  target_link_libraries(modeler_mesh_tests PRIVATE Modeler::mesh Modeler::io Catch2::Catch2WithMain)
  catch_discover_tests(modeler_mesh_tests DISCOVERY_MODE PRE_TEST)
endif()
