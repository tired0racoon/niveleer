# Photo-like rendering: a CPU path tracer (physically based materials, studio
# lighting, soft shadows on the floor). Built in; can be switched off.
modeler_add_plugin(modeler_render render.cpp)
find_package(Threads REQUIRED)
target_link_libraries(modeler_render PRIVATE Threads::Threads)
