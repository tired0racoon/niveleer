# The settings of a design as ops and reports for AI assistants: looks, print
# layout and check, render scene, publishing. Apart from libs/assist because it
# needs the print, analysis, mesh and publish libraries (publish uses assist).
add_library(modeler_assist_settings STATIC
  src/looks.cpp
  src/print_ops.cpp
  src/publish_ops.cpp
  src/render_ops.cpp
  src/settings.cpp)
add_library(Modeler::assist_settings ALIAS modeler_assist_settings)
target_include_directories(modeler_assist_settings PUBLIC include PRIVATE src)
target_link_libraries(modeler_assist_settings
  PUBLIC Modeler::assist Modeler::print
  PRIVATE Modeler::analysis Modeler::mesh Modeler::publish)
