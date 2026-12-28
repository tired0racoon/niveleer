# Terminal emulator widget (TerminalView): a pseudo terminal plus libvterm.
# A static library so the tests in tests/terminal link the same code as the app.
if(NOT TARGET niveleer_vterm)
  add_subdirectory(${PROJECT_SOURCE_DIR}/third_party/libvterm ${CMAKE_BINARY_DIR}/third_party/libvterm)
endif()

qt_add_library(modeler_terminal STATIC
  terminal_view.cpp terminal_view.h
  terminal_screen.cpp terminal_screen.h
  pty.h pty_common.cpp)
if(WIN32)
  target_sources(modeler_terminal PRIVATE pty_win.cpp)
else()
  target_sources(modeler_terminal PRIVATE pty_unix.cpp)
endif()
target_include_directories(modeler_terminal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(modeler_terminal PUBLIC Qt6::Widgets niveleer_vterm)  # terminal_screen.h includes vterm.h
if(UNIX AND NOT APPLE)
  target_link_libraries(modeler_terminal PRIVATE util)  # forkpty
endif()
add_library(Modeler::terminal ALIAS modeler_terminal)
