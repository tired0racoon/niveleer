find_package(OpenCASCADE CONFIG REQUIRED)

add_library(modeler_kernel STATIC src/kernel.cpp src/modeling.cpp src/construction.cpp src/surfaces.cpp)
add_library(Modeler::kernel ALIAS modeler_kernel)
target_include_directories(modeler_kernel PUBLIC include ${OpenCASCADE_INCLUDE_DIR})
# Modeling toolkits only; visualization toolkits are linked by the app.
target_link_libraries(modeler_kernel PUBLIC
  TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo
  TKPrim TKBO TKBool TKFillet TKShHealing TKMesh TKOffset TKFeat)
