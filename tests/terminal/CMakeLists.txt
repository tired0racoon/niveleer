# Terminal widget: libvterm model, pseudo terminal and the widget itself.
if(NOT TARGET modeler_terminal)
  return()  # built with the application only
endif()
find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_executable(modeler_terminal_tests test_screen.cpp test_pty.cpp test_main.cpp)
target_link_libraries(modeler_terminal_tests PRIVATE Modeler::terminal Catch2::Catch2)
catch_discover_tests(modeler_terminal_tests DISCOVERY_MODE PRE_TEST)
