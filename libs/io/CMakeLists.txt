find_package(libzip CONFIG REQUIRED)

add_library(modeler_io STATIC src/mdl.cpp src/project.cpp)
add_library(Modeler::io ALIAS modeler_io)
target_include_directories(modeler_io PUBLIC include)
target_link_libraries(modeler_io PUBLIC Modeler::core PRIVATE libzip::zip)
