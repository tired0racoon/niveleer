cmake_minimum_required(VERSION 3.25)

project(Niveleer VERSION 0.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MODELER_BUILD_APP   "Build the Qt desktop application" ON)
option(MODELER_BUILD_TESTS "Build tests" ON)

# All binaries and plugins land next to each other so the app finds plugins/ at runtime.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(MODELER_PLUGIN_OUTPUT_DIR      ${CMAKE_BINARY_DIR}/bin/plugins)

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_subdirectory(sdk)

# Subprojects are added as they are implemented (milestone M1+).
foreach(dir libs/core libs/kernel libs/sketch libs/features libs/assist libs/io libs/pluginhost
            libs/mesh libs/print libs/analysis
            libs/generators/fasteners libs/generators/joints libs/generators/shapes libs/generators/parts
            plugins/formats plugins/render
            plugins/fasteners plugins/joints plugins/shapes plugins/parts plugins/textures
            libs/publish libs/assist_settings
            tools/cli)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${dir}/CMakeLists.txt)
    add_subdirectory(${dir})
  endif()
endforeach()

if(MODELER_BUILD_APP AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
  add_subdirectory(app)
endif()

if(MODELER_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
  enable_testing()
  add_subdirectory(tests)
endif()

# Install rules and the Windows installer script (scripts\package.bat).
add_subdirectory(packaging)
