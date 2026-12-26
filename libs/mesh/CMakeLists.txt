# Mesh library: face-tagged meshes of bodies, mesh booleans (Manifold),
# surface textures, colours, lithophanes and reliefs, split with connectors.
find_package(manifold CONFIG REQUIRED)

add_library(modeler_mesh STATIC
  src/trimesh.cpp
  src/mesh_to_body.cpp
  src/boolean.cpp
  src/patterns.cpp
  src/texture.cpp
  src/color.cpp
  src/heightmap.cpp
  src/lithophane.cpp
  src/connectors.cpp
  src/features.cpp
  src/commands.cpp)
add_library(Modeler::mesh ALIAS modeler_mesh)
target_include_directories(modeler_mesh PUBLIC include)
target_link_libraries(modeler_mesh PUBLIC Modeler::features PRIVATE manifold::manifold)
