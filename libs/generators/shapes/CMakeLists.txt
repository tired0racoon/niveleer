# Shape generators: magnet and bearing pockets, box with lid, vent grille,
# knurling, gears, text, Gridfinity bins and baseplates.
find_package(OpenCASCADE CONFIG REQUIRED)

add_library(modeler_gen_shapes STATIC
  src/shapes.cpp
  src/pockets.cpp
  src/box_with_lid.cpp
  src/vent_grille.cpp
  src/knurl.cpp
  src/gear.cpp
  src/text.cpp
  src/font.cpp
  src/gridfinity.cpp)
add_library(Modeler::gen_shapes ALIAS modeler_gen_shapes)
target_include_directories(modeler_gen_shapes PUBLIC include PRIVATE src)
target_link_libraries(modeler_gen_shapes PUBLIC Modeler::features PRIVATE modeler_gen_support)
