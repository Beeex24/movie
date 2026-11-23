#pragma once

#include "destiny/core/Image.h"
#include "destiny/model/Effect.h"

#include <string_view>
#include <vector>

namespace destiny::render {

/// What a visual effect knows about the object it processes.
struct EffectContext {
    /// Image pixels per object pixel (object scale x preview scale). Pixel
    /// parameters (blur radius, crop) are multiplied by these, so results do
    /// not depend on the preview resolution or the object's size.
    double scaleX = 1.0;
    double scaleY = 1.0;
    double localSeconds = 0.0;     ///< time since the clip's first frame
    double remainingSeconds = 0.0; ///< time until the clip's last frame

    friend bool operator==(const EffectContext&, const EffectContext&) = default;
};

/// The image being processed and where its centre is relative to the
/// object's anchor (the transform position), in image pixels before the
/// object's own rotation. Crop moves the centre; scale and rotate effects
/// work around the anchor.
struct EffectedImage {
    RgbaImage image;
    double offsetX = 0.0;
    double offsetY = 0.0;
};

/// Processing half of a visual effect (see model::EffectInfo for the
/// descriptor). Pure function of its inputs: the same input always gives
/// the same pixels, so preview and export match.
using VideoEffectFn = void (*)(EffectedImage& img, const model::Effect& effect, const EffectContext& ctx);

/// nullptr for audio effects and unknown types.
[[nodiscard]] VideoEffectFn findVideoEffect(std::string_view type);

/// Applies the enabled visual effects in order. Unknown types are skipped
/// (counted in `skipped` when given). An effect may leave the image empty
/// (e.g. cropped away completely): later effects then do nothing.
void applyVideoEffects(EffectedImage& img, const std::vector<model::Effect>& effects, const EffectContext& ctx,
                       int* skipped = nullptr);

/// Linear gain of the enabled audio effects (product of "音量調整").
[[nodiscard]] double audioEffectGain(const std::vector<model::Effect>& effects);

// ---- building blocks (exposed for tests) ------------------------------------------

struct ColorAdjust {
    double brightness = 0.0; ///< -100..100 (adds up to +-50% of full scale)
    double contrast = 0.0;   ///< -100..100 (around mid grey)
    double saturation = 100; ///< percent; 0 = grey
    double gamma = 1.0;      ///< >1 brightens mid tones
    double hue = 0.0;        ///< degrees, luminance preserving rotation
};
void adjustColor(RgbaImage& img, const ColorAdjust& adjust);

/// Approximate Gaussian blur (three box passes) with radii in image pixels.
/// When `expand` is set the image grows by the blur extent on each side
/// (transparent outside), otherwise edges are extended (clamped).
/// Returns the number of pixels added on the left/top (0 without expand).
void blurImage(RgbaImage& img, double radiusX, double radiusY, bool expand, int* padX = nullptr, int* padY = nullptr);

/// Unsharp mask: out = in + amount * (in - blur(in)).
void sharpenImage(RgbaImage& img, double amount, double radiusX, double radiusY);

/// Resamples with an affine map: the output pixel centre (x+0.5, y+0.5) is
/// read from source position (a*x' + b*y' + c, d*x' + e*y' + f) where x', y'
/// are those centre coordinates. Bilinear, premultiplied, transparent outside.
[[nodiscard]] RgbaImage resampleAffine(const RgbaImage& src, int outWidth, int outHeight, double a, double b,
                                       double c, double d, double e, double f);

} // namespace destiny::render
