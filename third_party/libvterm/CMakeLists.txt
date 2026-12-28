# libvterm 0.3.3 (MIT, Paul Evans), vendored unchanged from the official release
# https://launchpad.net/libvterm . Only include/, src/ and LICENSE are kept; the
# encoding tables (src/encoding/*.inc) ship with the release.
enable_language(C)

add_library(niveleer_vterm STATIC
  src/encoding.c src/keyboard.c src/mouse.c src/parser.c src/pen.c
  src/screen.c src/state.c src/unicode.c src/vterm.c)
target_include_directories(niveleer_vterm PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(niveleer_vterm PROPERTIES
  C_STANDARD 99 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
# Third-party code: keep its warnings out of the build log.
if(MSVC)
  target_compile_options(niveleer_vterm PRIVATE /W0 /wd4996)
  target_compile_definitions(niveleer_vterm PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(niveleer_vterm PRIVATE -w)
endif()
add_library(Niveleer::vterm ALIAS niveleer_vterm)
