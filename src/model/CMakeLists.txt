# destiny_model: project data (assets, and from Phase 3 scenes/tracks/clips).
# Pure C++20: MUST NOT depend on Qt or FFmpeg (ARCHITECTURE.md §6-1).
add_library(destiny_model STATIC
    src/Animate.cpp
    src/CameraTargets.cpp
    src/Backup.cpp
    src/Effect.cpp
    src/EffectChain.cpp
    src/EffectEdit.cpp
    src/EffectPreset.cpp
    src/EffectRegistry.cpp
    src/Keyframe.cpp
    src/History.cpp
    src/MediaLibrary.cpp
    src/PathUtil.cpp
    src/Project.cpp
    src/ProjectSerializer.cpp
    src/TimelineEdit.cpp
)
add_library(Destiny::model ALIAS destiny_model)

target_include_directories(destiny_model PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(destiny_model
    PUBLIC Destiny::core
    PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(destiny_model PUBLIC cxx_std_20)
set_target_properties(destiny_model PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
destiny_set_warnings(destiny_model)
