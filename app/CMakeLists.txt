find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(qtadvanceddocking-qt6 CONFIG REQUIRED)
find_package(OpenCASCADE CONFIG REQUIRED)  # visualization toolkits
qt_standard_project_setup()


qt_add_executable(modeler_app WIN32
  src/main.cpp
  src/main_window.cpp src/main_window.h src/dock_layout.cpp src/dock_layout.h src/timeline_list.cpp src/timeline_list.h src/panel_kit.cpp src/panel_kit.h
  src/viewport.cpp src/viewport.h src/viewport_sketch.cpp src/viewport_preview.cpp src/viewport_handles.cpp
  src/main_window_sketch.cpp src/main_window_project.cpp src/project_panel.cpp src/project_panel.h  src/main_window_handles.cpp src/main_window_preview.cpp src/main_window_selection.cpp src/sketch_editor.cpp src/sketch_editor.h src/sketch_panel.cpp src/sketch_panel.h
  src/command_panel.cpp src/command_panel.h src/command_panel_form.cpp src/param_diagram.cpp src/param_diagram.h src/param_diagram_ctx.h src/panel_figures.h src/selection_panel.h src/selection_panel.cpp src/panel_figures.cpp src/param_diagram_generators.cpp src/choice_pictures.cpp
  src/icons.cpp src/icons.h src/icons_sketch.cpp src/icons_print.cpp src/icon_kit.cpp src/icon_kit.h src/brand.cpp src/brand.h
  src/parameters_dialog.cpp src/parameters_dialog.h src/settings_dialog.cpp src/settings_dialog.h src/theme.cpp src/theme.h src/packages.cpp src/packages.h src/smoke_kit.h src/main_window_ui.cpp src/main_window_print.cpp src/main_window_commands.cpp src/main_window_analysis.cpp src/main_window_assistant.cpp
  src/plugin_dialog.cpp src/plugin_dialog.h
  src/print_workspace.cpp src/print_workspace.h src/print_panel.cpp src/print_export.cpp src/print_text.h src/printer_dialog.cpp src/printer_dialog.h src/slicer_launch.cpp src/slicer_launch.h src/calibration_dialog.cpp src/calibration_dialog.h src/viewport_print.cpp
  src/descriptor_ui.cpp src/descriptor_ui.h src/command_panel_generic.cpp
  src/render_panel.cpp src/render_panel.h src/viewport_render.cpp src/render_scenes.cpp src/render_scenes.h src/render_set.cpp src/render_set.h src/render_pose.cpp src/render_pose.h src/gif_writer.cpp src/gif_writer.h
  src/publish_panel.cpp src/publish_panel.h src/publish_dialogs.cpp src/publish_i18n.cpp src/publish_text.h src/main_window_publish.cpp
  src/command_layout.cpp src/command_layout.h src/command_layout_smoke.cpp src/ribbon.cpp src/ribbon.h src/command_search.cpp src/command_search.h src/interface_icons.cpp src/interface_icons.h
  src/analysis_panel.cpp src/analysis_panel.h src/analysis_tools.h src/background_task.h src/texture_panel.cpp src/texture_panel.h src/customize_dialog.cpp src/customize_dialog.h src/mesh_overlay.cpp src/mesh_overlay.h src/viewport_overlays.cpp
  src/ts_translator.cpp src/ts_translator.h
  src/ai_chat.cpp src/ai_chat.h src/ai_client.cpp src/ai_client.h src/ai_icons.cpp src/ai_icons.h src/ai_settings.cpp src/ai_settings.h src/ai_text.cpp src/ai_text.h src/ai_window.cpp
  src/smoke_test.cpp src/smoke_panels.cpp src/app_errors.h src/error_text.cpp src/error_text.h
  src/window_shot.cpp src/window_shot.h src/video_writer.cpp src/video_writer.h src/demo_teapot.cpp src/demo_teapot2.cpp src/demo_teapot3.cpp src/demo_print.cpp src/demo_text.h)
set_target_properties(modeler_app PROPERTIES OUTPUT_NAME niveleer)
if(APPLE)
  # Niveleer.app; scripts/package-macos.sh adds the icon and the libraries.
  set_target_properties(modeler_app PROPERTIES
    OUTPUT_NAME Niveleer
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME Niveleer
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.tired0racoon.niveleer
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE niveleer.icns)
endif()
# Native feature plugins (SDK v4) resolve the feature library from the program on Linux and macOS.
if(COMMAND modeler_enable_native_plugins)
  modeler_enable_native_plugins(modeler_app)
endif()
target_compile_definitions(modeler_app PRIVATE MODELER_VERSION="${PROJECT_VERSION}")
target_link_libraries(modeler_app PRIVATE
  Qt6::Widgets ads::qtadvanceddocking-qt6
  $<$<PLATFORM_ID:Windows>:dbghelp>
  Modeler::features Modeler::assist Modeler::assist_settings Modeler::io Modeler::pluginhost
  Modeler::print Modeler::analysis Modeler::mesh Modeler::gen_joints Modeler::gen_shapes Modeler::publish
  $<TARGET_NAME_IF_EXISTS:Modeler::gen_fasteners> $<TARGET_NAME_IF_EXISTS:Modeler::gen_parts>
  TKService TKV3d TKOpenGl TKTopAlgo TKPrim TKMesh)
add_dependencies(modeler_app modeler_formats modeler_render)
# The generator plugins (commands built from descriptors), when they are built.
foreach(_generator_plugin modeler_fasteners modeler_joints modeler_shapes modeler_parts modeler_textures)
  if(TARGET ${_generator_plugin})
    add_dependencies(modeler_app ${_generator_plugin})
  endif()
endforeach()
if(WIN32)
  # Media Foundation: MP4 recording of demos (video_writer.cpp)
  target_link_libraries(modeler_app PRIVATE mfplat mfreadwrite mfuuid ole32)
endif()

# Make the build tree runnable: Qt looks for its platform/style plugins next to
# the executable. (Release packaging will use Qt's deployment tooling.)
if(WIN32)
  get_target_property(_qt_core_dll Qt6::Core IMPORTED_LOCATION_RELEASE)
  get_filename_component(_qt_prefix "${_qt_core_dll}" DIRECTORY)
  set(_qt_plugins "${_qt_prefix}/../Qt6/plugins")
  add_custom_command(TARGET modeler_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:modeler_app>/platforms $<TARGET_FILE_DIR:modeler_app>/styles
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_qt_plugins}/platforms/qwindows.dll" $<TARGET_FILE_DIR:modeler_app>/platforms/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_qt_plugins}/styles/qmodernwindowsstyle.dll" $<TARGET_FILE_DIR:modeler_app>/styles/
    VERBATIM)
endif()

# Translations are Qt Linguist .ts files loaded at runtime by TsTranslator.
file(GLOB modeler_app_translations RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.ts)
qt_add_resources(modeler_app "translations" PREFIX "/" FILES ${modeler_app_translations})

# Executable icon and version info (the .ico is generated by --write-brand).
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/niveleer.ico")
  configure_file(resources/niveleer.rc.in niveleer.rc @ONLY)
  target_sources(modeler_app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/niveleer.rc")
endif()
