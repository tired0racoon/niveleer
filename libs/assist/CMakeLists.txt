# AI assistance: feature catalogue, batch edits, reports, software pictures,
# MCP and the live link to the open window. No Qt, so niveleer-cli uses it too.
find_package(ZLIB REQUIRED)

add_library(modeler_assist STATIC
  src/builtin_descriptors.cpp
  src/catalog.cpp
  src/chat.cpp
  src/chat_claude.cpp
  src/chat_acp.cpp
  src/chat_codex.cpp
  src/client_context.cpp
  src/geometry_info.cpp
  src/inspect.cpp
  src/live.cpp
  src/ops.cpp
  src/png.cpp
  src/properties.cpp
  src/render.cpp
  src/tools.cpp)
add_library(Modeler::assist ALIAS modeler_assist)
target_include_directories(modeler_assist PUBLIC include)
target_link_libraries(modeler_assist PUBLIC Modeler::features PRIVATE ZLIB::ZLIB)
if(WIN32)
  target_link_libraries(modeler_assist PRIVATE advapi32)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(modeler_assist PUBLIC Threads::Threads)
endif()
