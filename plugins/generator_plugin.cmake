# Built-in plugins that carry the generator and mesh libraries' history
# features and commands (SDK v4 native path), so each package can be switched
# off in the plugin manager.
#
#   modeler_add_generator_plugin(<target> LIBRARIES <lib>... SOURCES <src>...)
#
# Windows: the plugin links its libraries (and through them the feature
# library); OpenCascade comes from the host's DLLs.
# Linux and macOS: the plugin is compiled against the headers only. The
# program links the same libraries and keeps every object of them (see
# app/src/packages.cpp), so the plugin resolves them, the feature library and
# OpenCascade from the program (modeler_enable_native_plugins).
function(modeler_add_generator_plugin target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LIBRARIES;SOURCES")
  modeler_add_native_plugin(${target} ${arg_SOURCES})
  if(WIN32)
    target_link_libraries(${target} PRIVATE ${arg_LIBRARIES})
  else()
    foreach(lib ${arg_LIBRARIES})
      target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:${lib},INTERFACE_INCLUDE_DIRECTORIES>)
    endforeach()
  endif()
endfunction()
