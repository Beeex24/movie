# destiny_render: turns the document into pictures.
# Pure C++20 (core + model). The decoding of layer images happens in the
# application's renderer thread through the media module.
add_library(destiny_render STATIC
    src/AudioPlan.cpp
    src/Effects.cpp
    src/Parallel.cpp
    src/FramePlan.cpp
)
add_library(Destiny::render ALIAS destiny_render)

target_include_directories(destiny_render PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
find_package(Threads REQUIRED)
target_link_libraries(destiny_render PUBLIC Destiny::core Destiny::model PRIVATE Threads::Threads)
target_compile_features(destiny_render PUBLIC cxx_std_20)
set_target_properties(destiny_render PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
destiny_set_warnings(destiny_render)
