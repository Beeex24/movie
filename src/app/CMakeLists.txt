# miniaudio implementation: third-party code, compiled without our warning set.
add_library(destiny_miniaudio STATIC audio/MiniaudioImpl.cpp)
target_include_directories(destiny_miniaudio SYSTEM PUBLIC "${DESTINY_MINIAUDIO_DIR}")
target_compile_definitions(destiny_miniaudio PUBLIC MA_NO_DECODING MA_NO_ENCODING MA_NO_GENERATION
    MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE)
set_target_properties(destiny_miniaudio PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
find_package(Threads REQUIRED)
target_link_libraries(destiny_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(NOT WIN32)
    target_link_libraries(destiny_miniaudio PUBLIC m)
endif()
if(MSVC)
    target_compile_options(destiny_miniaudio PRIVATE /W0)
else()
    target_compile_options(destiny_miniaudio PRIVATE -w)
endif()

# destiny_ui: all Qt Widgets code, as a library so it can be unit tested.
add_library(destiny_ui STATIC
    AppSession.cpp            AppSession.h
    MainWindow.cpp            MainWindow.h
    ProjectSettingsDialog.cpp ProjectSettingsDialog.h
    actions/ActionManager.cpp actions/ActionManager.h
    actions/AppActions.cpp    actions/AppActions.h
    actions/EditBindings.cpp  actions/EditBindings.h
    audio/AudioEngine.cpp     audio/AudioEngine.h
    panels/DockLayout.cpp     panels/DockLayout.h
    panels/DockTitleBar.cpp   panels/DockTitleBar.h
    media/MediaFormatting.cpp media/MediaFormatting.h
    media/MediaImportController.cpp media/MediaImportController.h
    media/MediaItemDelegate.cpp media/MediaItemDelegate.h
    media/MediaLibraryModel.cpp media/MediaLibraryModel.h
    media/Paths.h
    media/ThumbnailCache.cpp  media/ThumbnailCache.h
    media/WaveformCache.cpp   media/WaveformCache.h
    panels/EmptyState.cpp     panels/EmptyState.h
    panels/MediaPanel.cpp     panels/MediaPanel.h
    panels/PanelHeader.cpp    panels/PanelHeader.h
    panels/PanelRegistry.cpp  panels/PanelRegistry.h
    panels/PreviewPanel.cpp   panels/PreviewPanel.h
    playback/PlaybackController.cpp playback/PlaybackController.h
    preview/LayerRasterizer.cpp preview/LayerRasterizer.h
    export/ExportDialog.cpp export/ExportDialog.h
    settings/Preferences.cpp settings/Preferences.h
    support/Log.cpp support/Log.h
    settings/PreferencesDialog.cpp settings/PreferencesDialog.h
    project/Autosave.cpp project/Autosave.h
    export/Exporter.cpp export/Exporter.h
    preview/FrameRenderer.cpp preview/FrameRenderer.h
    preview/PreviewInteraction.cpp preview/PreviewInteraction.h
    preview/Preview3DTools.cpp preview/Preview3DTools.h
    preview/Gizmo.cpp preview/Gizmo.h
    preview/CameraNavigation.cpp preview/CameraNavigation.h
    effects/EffectBrowser.cpp
    effects/EffectBrowser.h
    effects/EffectCard.cpp
    effects/EffectCard.h
    effects/EffectsPanel.cpp
    effects/EffectsPanel.h
    effects/ParamEditors.cpp
    effects/TransitionView.cpp
    effects/TransitionView.h
    gpu/GlEffectBackend.cpp
    gpu/GlEffectBackend.h
    effects/ParamEditors.h
    properties/PropertiesPanel.cpp properties/PropertiesPanel.h
    properties/CameraProperties.cpp properties/CameraProperties.h
    properties/LinkProperties.cpp properties/LinkProperties.h
    tracking/MotionTrackingDialog.cpp tracking/MotionTrackingDialog.h
    tracking/MotionTrackingJob.cpp tracking/MotionTrackingJob.h
    tracking/TrackView.cpp tracking/TrackView.h
    properties/PropertyWidgets.cpp properties/PropertyWidgets.h
    keyframes/BezierDialog.cpp keyframes/BezierDialog.h
    keyframes/KeyframeButton.cpp keyframes/KeyframeButton.h
    keyframes/ExpressionDialog.cpp keyframes/ExpressionDialog.h
    keyframes/MotionButton.cpp keyframes/MotionButton.h
    custom/CustomObjects.cpp custom/CustomObjects.h
    effects/CurveWidget.cpp effects/CurveWidget.h
    properties/CustomObjectProperties.cpp properties/CustomObjectProperties.h
    custom/BuiltinCustomObjects.cpp
    custom/ShapeObject.cpp custom/ShapeObject.h
    custom/LuaCustomObjects.cpp custom/LuaCustomObjects.h
    preview/PreviewPresenter.cpp preview/PreviewPresenter.h
    preview/PreviewRenderer.cpp preview/PreviewRenderer.h
    preview/PreviewView.cpp   preview/PreviewView.h
    preview/MotionPath.cpp preview/MotionPath.h
    timeline/TimelineCanvas.cpp timeline/TimelineCanvas.h
    timeline/TimelineController.cpp timeline/TimelineController.h
    timeline/TimelineGeometry.cpp timeline/TimelineGeometry.h
    timeline/TimelinePanel.cpp timeline/TimelinePanel.h
    theme/Icons.cpp           theme/Icons.h
    theme/Theme.cpp           theme/Theme.h
)
add_library(Destiny::ui ALIAS destiny_ui)
target_include_directories(destiny_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(destiny_ui PUBLIC DESTINY_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(destiny_ui PRIVATE destiny_lua)
target_link_libraries(destiny_ui PUBLIC Destiny::core Destiny::model Destiny::media Destiny::render Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
    PRIVATE destiny_miniaudio)
if(WIN32)
    target_link_libraries(destiny_ui PRIVATE ole32) # CoInitializeEx for the export thread (Media Foundation)
endif()
destiny_set_warnings(destiny_ui)

# The executable is only main().
qt_add_executable(destiny main.cpp)
if(WIN32)
    target_sources(destiny PRIVATE "${PROJECT_SOURCE_DIR}/resources/destiny.rc")
endif()
qt_add_resources(destiny "app_icon"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}/resources"
    FILES "${PROJECT_SOURCE_DIR}/resources/destiny-256.png")
set_target_properties(destiny PROPERTIES
    OUTPUT_NAME "Destiny"
    WIN32_EXECUTABLE ON
)
target_link_libraries(destiny PRIVATE Destiny::ui)
destiny_set_warnings(destiny)
if(DESTINY_DISTRIBUTION)
    target_compile_definitions(destiny PRIVATE DESTINY_DISTRIBUTION_BUILD)
endif()

# --- Windows: make the build tree runnable -----------------------------------
if(WIN32 AND FFmpeg_RUNTIME_DIR)
    file(GLOB _ffmpeg_dlls "${FFmpeg_RUNTIME_DIR}/*.dll")
    if(_ffmpeg_dlls)
        add_custom_command(TARGET destiny POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_ffmpeg_dlls} $<TARGET_FILE_DIR:destiny>
            COMMENT "Copying FFmpeg DLLs next to Destiny.exe")
    endif()
endif()

# --- Install / deploy ----------------------------------------------------------
install(TARGETS destiny RUNTIME DESTINATION .)
if(WIN32)
    # Destiny.exe sits at the top of the installed folder (not in bin\): the
    # Qt DLLs and qt.conf go next to it, plugins\ below (translations\ is
    # Qt's default for QT_DEPLOY_TRANSLATIONS_DIR).
    # (qt_generate_deploy_app_script would put the DLLs into bin\, where
    # Destiny.exe cannot find them.) The Visual C++ runtime is installed
    # app-locally below, so windeployqt's vc_redist installer is left out.
    qt_generate_deploy_script(TARGET destiny
        OUTPUT_SCRIPT _destiny_deploy_script
        CONTENT "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"$<TARGET_FILE_NAME:destiny>\"
    BIN_DIR .
    LIB_DIR .
    PLUGINS_DIR plugins
    DEPLOY_TOOL_OPTIONS --no-compiler-runtime
)")
    install(SCRIPT ${_destiny_deploy_script})
    # Visual C++ runtime DLLs next to Destiny.exe: starts on a PC without the
    # Visual C++ Redistributable installed.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE) # the Universal CRT is part of Windows 10/11
    include(InstallRequiredSystemLibraries)
    if(FFmpeg_RUNTIME_DIR)
        # Forward slashes: a Windows path (from FFMPEG_ROOT) would be read with
        # "\a" etc. as escapes inside the generated install script.
        file(TO_CMAKE_PATH "${FFmpeg_RUNTIME_DIR}" _ffmpeg_bin)
        install(DIRECTORY "${_ffmpeg_bin}/" DESTINATION . FILES_MATCHING PATTERN "*.dll")
        # FFmpeg's own license text from the build package (BtbN: LICENSE.txt next to bin/).
        get_filename_component(_ffmpeg_root "${_ffmpeg_bin}" DIRECTORY)
        install(FILES "${_ffmpeg_root}/LICENSE.txt" DESTINATION licenses RENAME FFmpeg-LICENSE.txt OPTIONAL)
    endif()
endif()
# License notices travel with the program (LGPL / MIT conditions).
install(FILES
    "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    "${PROJECT_SOURCE_DIR}/LICENSES.md"
    # Full license texts Qt (LGPL-3.0, which refers to GPL-3.0) and FFmpeg
    # (LGPL-2.1) require to be shipped; kept in the repository (verbatim FSF
    # texts) so packaging needs no download.
    "${PROJECT_SOURCE_DIR}/resources/licenses/lgpl-3.0.txt"
    "${PROJECT_SOURCE_DIR}/resources/licenses/gpl-3.0.txt"
    "${PROJECT_SOURCE_DIR}/resources/licenses/lgpl-2.1.txt"
    DESTINATION licenses)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/lua/LICENSE.txt" DESTINATION licenses RENAME Lua-LICENSE.txt)
# Example custom object scripts (カスタムオブジェクト), loaded from "scripts" next to the program.
install(DIRECTORY "${PROJECT_SOURCE_DIR}/scripts/" DESTINATION scripts FILES_MATCHING PATTERN "*.lua")
target_compile_definitions(destiny_ui PRIVATE DESTINY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
