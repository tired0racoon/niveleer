add_library(modeler_pluginhost STATIC src/plugin_manager.cpp)
add_library(Modeler::pluginhost ALIAS modeler_pluginhost)
target_include_directories(modeler_pluginhost PUBLIC include)
target_link_libraries(modeler_pluginhost PUBLIC Modeler::sdk Modeler::features Modeler::kernel ${CMAKE_DL_LIBS})
