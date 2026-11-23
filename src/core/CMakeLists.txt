# destiny_core: editing engine foundation.
# Pure C++20. MUST NOT depend on Qt or FFmpeg.
add_library(destiny_core STATIC
    src/MulDiv.cpp
    src/Rational.cpp
    src/FrameRate.cpp
    src/Time.cpp
    src/Timecode.cpp
    src/Uuid.cpp
    src/MediaInfo.cpp
    src/Image.cpp
)
add_library(Destiny::core ALIAS destiny_core)

target_include_directories(destiny_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(destiny_core PUBLIC cxx_std_20)
# Engine modules are Qt-free: no moc/uic/rcc.
set_target_properties(destiny_core PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
destiny_set_warnings(destiny_core)
