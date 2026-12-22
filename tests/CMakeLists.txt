# Catch2 v3 (BSL-1.0). Used only for tests; never shipped with the app.
find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
    include(FetchContent)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.7.1
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
endif()
include(Catch)
# List the test cases when ctest runs, not right after linking: on Windows the
# test programs need the Qt and FFmpeg DLLs on PATH, which the build step does
# not have (the build would otherwise fail with 0xc0000135, DLL not found).
set(CMAKE_CATCH_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
# Test case names must be ASCII: ctest passes each name to the test program on
# the command line, and Windows turns other characters into "?" there.

add_executable(destiny_core_tests
    core/test_muldiv.cpp
    core/test_rational.cpp
    core/test_time.cpp
    core/test_timecode.cpp
    core/test_uuid.cpp
)
target_link_libraries(destiny_core_tests PRIVATE Destiny::core Catch2::Catch2WithMain)
destiny_set_warnings(destiny_core_tests)
catch_discover_tests(destiny_core_tests)

# --- Test media (generated at build time with the ffmpeg CLI) ------------------
find_program(DESTINY_FFMPEG_EXECUTABLE ffmpeg HINTS "${FFMPEG_ROOT}/bin" "$ENV{FFMPEG_ROOT}/bin")
set(DESTINY_TEST_MEDIA_DIR "${CMAKE_BINARY_DIR}/test_media")
if(DESTINY_FFMPEG_EXECUTABLE)
    add_custom_command(
        OUTPUT "${DESTINY_TEST_MEDIA_DIR}/.stamp"
        COMMAND ${CMAKE_COMMAND} -DFFMPEG=${DESTINY_FFMPEG_EXECUTABLE} -DOUT=${DESTINY_TEST_MEDIA_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/media/GenerateTestMedia.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/media/GenerateTestMedia.cmake
        COMMENT "Generating test media")
    add_custom_target(destiny_test_media DEPENDS "${DESTINY_TEST_MEDIA_DIR}/.stamp")
else()
    message(WARNING "ffmpeg executable not found: media tests that need files will be skipped")
    add_custom_target(destiny_test_media)
endif()

add_executable(destiny_media_tests
    media/test_ffmpeg_info.cpp
    media/test_probe.cpp
    media/test_thumbnail.cpp
    media/test_video_decoder.cpp
    media/test_audio_decoder.cpp
    media/test_media_writer.cpp
)
target_compile_definitions(destiny_media_tests PRIVATE DESTINY_TEST_MEDIA_DIR="${DESTINY_TEST_MEDIA_DIR}")
target_link_libraries(destiny_media_tests PRIVATE Destiny::media Catch2::Catch2WithMain)
add_dependencies(destiny_media_tests destiny_test_media)
destiny_set_warnings(destiny_media_tests)
# Catch2 exits with 4 when a test SKIPs (e.g. an encoder is missing for test media).
catch_discover_tests(destiny_media_tests PROPERTIES SKIP_RETURN_CODE 4)

add_executable(destiny_render_tests
    render/test_audio_plan.cpp
    render/test_blur_effects.cpp
    render/test_color_effects.cpp
    render/test_effects.cpp
    render/test_staging_effects.cpp
    render/test_light_effects.cpp
    render/test_transform_effects.cpp
    render/test_keyframe_render.cpp
    render/test_parallel.cpp
    render/test_space3d.cpp
    render/test_space3d_stability.cpp
    render/test_frame_plan.cpp
    render/test_blend_modes.cpp
    render/test_phase1_effects.cpp
    render/test_phase2_effects.cpp
    render/test_phase3_render.cpp
    render/test_motion_tracking.cpp
    render/test_partial_blur.cpp
    support/RegisterEffects.cpp
)
target_link_libraries(destiny_render_tests PRIVATE Destiny::render Catch2::Catch2WithMain)
destiny_set_warnings(destiny_render_tests)
catch_discover_tests(destiny_render_tests)

add_executable(destiny_model_tests
    model/test_backup.cpp
    model/test_effect_system.cpp
    model/test_effects.cpp
    model/test_history.cpp
    model/test_keyframes.cpp
    model/test_media_library.cpp
    model/test_project_serializer.cpp
    model/test_timeline_edit.cpp
    model/test_extended_drawing.cpp
    model/test_camera_object.cpp
    model/test_camera_targets.cpp
    model/test_camera_animation.cpp
    model/test_motion.cpp
    model/test_custom_objects.cpp
    model/test_phase3_model.cpp
    model/test_motion_tracks.cpp
    support/RegisterEffects.cpp
)
target_link_libraries(destiny_model_tests PRIVATE Destiny::model Destiny::render Catch2::Catch2WithMain)
destiny_set_warnings(destiny_model_tests)
catch_discover_tests(destiny_model_tests)

add_executable(destiny_ui_tests
    app/test_main.cpp
    app/test_ui.cpp
    app/test_media_ui.cpp
    app/test_timeline_ui.cpp
    app/test_preview_ui.cpp
    app/test_object_ui.cpp
    app/test_audio_ui.cpp
    app/test_blur_ui.cpp
    app/test_effect_system_ui.cpp
    app/test_effects_ui.cpp
    app/test_render_quality_ui.cpp
    app/test_gpu_effects.cpp
    app/test_transition_ui.cpp
    app/test_keyframes_ui.cpp
    app/test_extended_ui.cpp
    app/test_camera_ui.cpp
    app/test_motion_path_ui.cpp
    app/test_blend_ui.cpp
    app/test_text_decoration_ui.cpp
    app/test_custom_objects_ui.cpp
    app/test_phase1_ui.cpp
    app/test_phase2_ui.cpp
    app/test_phase3_ui.cpp
    app/test_motion_tracking_ui.cpp
    app/test_gizmo.cpp
    app/test_camera_export.cpp
    app/test_export.cpp
    app/test_project_safety.cpp
    support/RegisterEffects.cpp
)
target_compile_definitions(destiny_ui_tests PRIVATE DESTINY_TEST_MEDIA_DIR="${DESTINY_TEST_MEDIA_DIR}"
    DESTINY_SCRIPTS_DIR="${PROJECT_SOURCE_DIR}/scripts")
target_link_libraries(destiny_ui_tests PRIVATE Destiny::ui Catch2::Catch2)
add_dependencies(destiny_ui_tests destiny_test_media)
destiny_set_warnings(destiny_ui_tests)
catch_discover_tests(destiny_ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" SKIP_RETURN_CODE 4)

# GUI smoke test: launches the real executable and requires exit code 0.
add_test(NAME app_smoke_test COMMAND destiny --smoke-test)
# offscreen works on Windows and Linux CI runners without a desktop session.
set_tests_properties(app_smoke_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DESTINY_AUDIO_BACKEND=null")

# GPU effects need OpenGL: the offscreen platform has none, so on Linux run
# them once more on a virtual X display (Mesa) when xvfb-run is installed.
find_program(XVFB_RUN xvfb-run)
if(XVFB_RUN AND UNIX AND NOT APPLE)
    add_test(NAME gpu_effects_xvfb
             COMMAND ${XVFB_RUN} -a env QT_QPA_PLATFORM=xcb $<TARGET_FILE:destiny_ui_tests> "[gpu]")
    set_tests_properties(gpu_effects_xvfb PROPERTIES SKIP_RETURN_CODE 4 TIMEOUT 600)
endif()

# Benchmark tool (built, not run by ctest): destiny_bench_preview <video> [frames]
add_executable(destiny_bench_preview bench/bench_preview.cpp)
target_link_libraries(destiny_bench_preview PRIVATE Destiny::ui)
destiny_set_warnings(destiny_bench_preview)
