# Exchange formats: STEP, IGES and BREP (exact geometry) and STL, OBJ, PLY,
# glTF and 3MF (meshes). Built in; can be switched off in the plugin manager.
find_package(OpenCASCADE CONFIG REQUIRED)
find_package(libzip CONFIG REQUIRED)
modeler_add_plugin(modeler_formats formats.cpp cad.cpp mesh_export.cpp mesh_import.cpp)
target_link_libraries(modeler_formats PRIVATE TKDESTEP TKDEIGES TKXSBase TKDE TKShHealing TKBRep TKTopAlgo TKGeomBase TKG3d
                      TKMath TKernel libzip::zip)
target_include_directories(modeler_formats PRIVATE ${OpenCASCADE_INCLUDE_DIR})
