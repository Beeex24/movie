# destiny_render: turns the document into pictures.
# Pure C++20 (core + model). The decoding of layer images happens in the
# application's renderer thread through the media module.
add_library(destiny_render STATIC
    src/AudioPlan.cpp
    src/EffectEngine.cpp
    src/EffectKernels.cpp
    src/Parallel.cpp
    src/FramePlan.cpp
    src/Space3D.cpp
    # Built-in effects: one file per effect (see effects/BuiltinEffects.h).
    src/effects/BuiltinEffects.cpp
    src/effects/BlurKernels.cpp
    src/effects/ChannelEffects.cpp
    src/effects/ChannelShift.h
    src/effects/BlurKernels.h
    src/effects/ColorCorrection.cpp
    src/effects/ColorRange.cpp
    src/effects/ColorShift.cpp
    src/effects/ColorTone.cpp
    src/effects/Crop.cpp
    src/effects/Diffuse.cpp
    src/effects/ImageLoop.cpp
    src/effects/Invert.cpp
    src/effects/LensBlur.cpp
    src/effects/LightCommon.cpp
    src/effects/LightCommon.h
    src/effects/Monochrome.cpp
    src/effects/Mosaic.cpp
    src/effects/MotionBlur.cpp
    src/effects/RadialBlur.cpp
    src/effects/Raster.cpp
    src/effects/Edge.cpp
    src/effects/Fade.cpp
    src/effects/Flash.cpp
    src/effects/Glow.cpp
    src/effects/GaussianBlur.cpp
    src/effects/GpuPlans.cpp
    src/effects/GpuPlans.h
    src/effects/Rotate.cpp
    src/effects/Flip.cpp
    src/effects/Keying.cpp
    src/Expression.cpp
    src/Placement.cpp
    src/MotionTracker.cpp
    src/ShapeGeometry.cpp
    src/effects/WarpCommon.cpp
    src/effects/PartialBlur.cpp
    src/effects/WarpEffects.cpp
    src/effects/OpticsEffects.cpp
    src/effects/FractalNoise.cpp
    src/effects/MaskEffects.cpp
    src/effects/ToneEffects.cpp
    src/effects/Scale.cpp
    src/effects/Sharpen.cpp
    src/effects/Transitions.cpp
    src/effects/Vibrate.cpp
    src/effects/Wipe.cpp
    src/effects/Volume.cpp
)
add_library(Destiny::render ALIAS destiny_render)

target_include_directories(destiny_render PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
find_package(Threads REQUIRED)
target_link_libraries(destiny_render PUBLIC Destiny::core Destiny::model PRIVATE Threads::Threads destiny_lua)
target_compile_features(destiny_render PUBLIC cxx_std_20)
set_target_properties(destiny_render PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
destiny_set_warnings(destiny_render)
