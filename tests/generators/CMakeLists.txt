# Generator test suites, one folder per package (fasteners, joints, shapes).
foreach(pkg fasteners joints shapes)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${pkg}/CMakeLists.txt)
    add_subdirectory(${pkg})
  endif()
endforeach()
