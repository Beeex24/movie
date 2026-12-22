#pragma once

// Built-in effects: one source file each in this folder. To add an effect,
// write <Name>.cpp with a define<Name>() function and add it to
// BuiltinEffects.cpp. Nothing else in the engine or the UI changes.

#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Parallel.h"

#include <array>
#include <cstddef>
#include <optional>
#include <cstdint>
#include <string>
#include <vector>

namespace destiny::render::builtin {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr int kMaxSide = 16384; ///< refuse images larger than this (memory)

inline std::size_t sz(int v)
{
    return static_cast<std::size_t>(v);
}

/// Calls fn(pixel) for every visible (alpha > 0) pixel, in parallel. The
/// pixel is straight-alpha RGBA. fn must only touch that pixel.
template <typename Fn>
void forEachVisiblePixel(RgbaImage& img, Fn&& fn)
{
    const auto count = static_cast<int>(img.pixels.size() / 4);
    parallelFor(count, 16384, [&](int p0, int p1) {
        for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
            std::uint8_t* p = &img.pixels[i];
            if (p[3] != 0) {
                fn(p);
            }
        }
    });
}

/// Shorthands for parameter descriptors.
model::EffectParamInfo numberParam(std::string key, std::string label, double min, double max, double def,
                                   double step, int decimals, std::string unit, std::string description = {},
                                   model::ParamUi ui = model::ParamUi::Slider);
model::EffectParamInfo boolParam(std::string key, std::string label, bool def, std::string description = {});
model::EffectParamInfo intParam(std::string key, std::string label, int min, int max, int def,
                                std::string description = {});
/// Colour (0xRRGGBBAA), not animatable.
model::EffectParamInfo colorParam(std::string key, std::string label, std::uint32_t rgba, std::string description = {});
model::EffectParamInfo choiceParam(std::string key, std::string label, std::vector<std::string> choices, int def,
                                   std::string description = {});
/// Point in object pixels (X and Y each keyframeable).
model::EffectParamInfo pointParam(std::string key, std::string label, double min, double max, double defX,
                                  double defY, std::string description = {});

/// The shared "元画像との混合" parameter (key "mix", 0..100 %, default 0).
model::EffectParamInfo mixParam();
/// Blends the effect result back towards `original` by the "mix" value.
void applyMix(EffectedImage& img, const RgbaImage& original, const model::Effect& e);
/// True when "mix" is 100 % (the effect cannot be seen).
bool fullyMixed(const model::Effect& e);

EffectDefinition defineColorCorrection();
EffectDefinition defineGaussianBlur();
EffectDefinition defineSharpen();
EffectDefinition definePartialBlur();
EffectDefinition defineCrop();
EffectDefinition defineScale();
EffectDefinition defineRotate();
EffectDefinition defineFlip();
EffectDefinition defineChromaKey();
EffectDefinition defineLumaKey();
EffectDefinition defineMask();
EffectDefinition defineDisplacementMap();
EffectDefinition defineCornerPin();
EffectDefinition defineMeshWarp();
EffectDefinition defineBezierWarp();
EffectDefinition defineTurbulentDisplace();
EffectDefinition defineLensFlare();
EffectDefinition defineBloom();
EffectDefinition defineChromaticAberration();
EffectDefinition defineFractalNoise();
EffectDefinition defineToneCurve();
EffectDefinition defineLevels();
EffectDefinition defineLut();
/// For tests: a .cube file's mapping of one colour (0..1), empty when invalid.
std::optional<std::array<double, 3>> cubeLookupForTest(const std::string& cubeText, double r, double g, double b);
EffectDefinition defineFade();
EffectDefinition defineVolume();
EffectDefinition defineColorTone();
EffectDefinition defineMonochrome();
EffectDefinition defineInvert();
EffectDefinition defineColorShift();
EffectDefinition defineColorRange();
EffectDefinition defineRadialBlur();
EffectDefinition defineMotionBlur();
EffectDefinition defineLensBlur();
EffectDefinition defineDirectionalBlur();
EffectDefinition defineEdge();
EffectDefinition defineRaster();
EffectDefinition defineMosaic();
EffectDefinition defineVibrate();
EffectDefinition defineGlow();
EffectDefinition defineEmission();
EffectDefinition defineDiffuse();
EffectDefinition defineFlash();
EffectDefinition defineWipe();
EffectDefinition defineImageLoop();
EffectDefinition defineRgbShift();
EffectDefinition defineChannelSplit();
/// シーンチェンジ (target Transition): fade, crossfade, wipe, mask.
std::vector<EffectDefinition> defineTransitions();

/// A preview-draggable pivot point relative to the object's position (key "center").
model::EffectParamInfo pivotParam(std::string description);
/// Pivot (key "center") in image pixels, relative to the object's position.
void pivotOf(const model::Effect& e, const EffectContext& ctx, double& px, double& py);

/// Grows `img` by padX / padY transparent pixels on each side.
[[nodiscard]] RgbaImage padImage(const RgbaImage& img, int padX, int padY);

} // namespace destiny::render::builtin
