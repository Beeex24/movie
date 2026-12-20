#pragma once

#include <array>
#include "destiny/core/Image.h"
#include "destiny/model/Effect.h"

#include <cstdint>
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
    /// Stable per object (derived from the clip id): effects with "random"
    /// behaviour combine it with their own id and the time, so a frame always
    /// looks the same (preview, export, re-render).
    std::uint64_t seed = 0;
    /// Draft quality (preview while playing, or a "light" preview setting):
    /// heavy effects use fewer samples / passes. Never set for export.
    bool draft = false;

    friend bool operator==(const EffectContext&, const EffectContext&) = default;
};

/// The image being processed and where its centre is relative to the
/// object's anchor (the transform position), in image pixels before the
/// object's own rotation. Crop moves the centre; scale and rotate effects
/// work around the anchor.
/// Size and centre of the image one effect received (EffectedImage::stages).
struct EffectStage {
    model::EffectId effect;
    int width = 0;
    int height = 0;
    double offsetX = 0.0;
    double offsetY = 0.0;
};

struct EffectedImage {
    RgbaImage image;
    double offsetX = 0.0;
    double offsetY = 0.0;
    /// Filled by applyVideoEffects: the input of each enabled effect, for
    /// the preview handles placed on that image (HandleOrigin::EffectInput).
    std::vector<EffectStage> stages;
};

/// Function form of a visual effect's processing (see EffectDefinition.h).
/// Pure function of its inputs: the same input always gives the same pixels,
/// so preview and export match.
using VideoEffectFn = void (*)(EffectedImage& img, const model::Effect& effect, const EffectContext& ctx);

/// Images before and after each effect of one applyVideoEffects() call, for
/// tools that show what an effect does (and for tests). after[i] belongs to
/// effects[i]; skipped (disabled, unknown, audio) effects repeat the previous image.
struct EffectTrace {
    EffectedImage before;
    std::vector<EffectedImage> after;
};

/// THE entry point for visual effects, used by the preview and the export
/// alike. Applies the enabled effects in order with the registered
/// processors (EffectDefinition.h). Unknown types are skipped (counted in
/// `skipped`). An effect may leave the image empty (e.g. cropped away
/// completely): later effects then do nothing.
void applyVideoEffects(EffectedImage& img, const std::vector<model::Effect>& effects, const EffectContext& ctx,
                       int* skipped = nullptr, EffectTrace* trace = nullptr);

/// Linear gain of the enabled audio effects' constant values (product of the
/// registered audio gains, e.g. "音量調整"). Keyframed gains: see AudioPlan.
[[nodiscard]] double audioEffectGain(const std::vector<model::Effect>& effects);

// ---- building blocks (exposed for tests) ------------------------------------------

/// Per-pixel colour adjustment, in this order: brightness, contrast, gamma
/// (one curve), channel gains, then saturation and hue (one 3x3 matrix).
struct ColorAdjust {
    double brightness = 0.0; ///< -100..100 (adds up to +-50% of full scale)
    double contrast = 0.0;   ///< -100..100 (around mid grey)
    double saturation = 100; ///< percent; 0 = grey
    double gamma = 1.0;      ///< >1 brightens mid tones
    double hue = 0.0;        ///< degrees, luminance preserving rotation
    std::array<double, 3> gain{1.0, 1.0, 1.0}; ///< R, G, B multipliers (white balance, channel levels)

    [[nodiscard]] bool isIdentity() const noexcept;
};
void adjustColor(RgbaImage& img, const ColorAdjust& adjust);

/// The tables adjustColor uses (shared with the GPU version): per channel
/// the curve (0..255, before rounding) and its rounded table, then the
/// saturation/hue matrix applied to the curve values.
struct ColorAdjustTables {
    std::array<std::array<double, 256>, 3> curves{};
    std::array<std::array<std::uint8_t, 256>, 3> lut{};
    std::array<std::array<double, 3>, 3> m{};
    bool curveIsIdentity = true;
    bool matrixIsIdentity = true;
};
[[nodiscard]] ColorAdjustTables prepareColorAdjust(const ColorAdjust& adjust);

/// Channel gains for a colour temperature and tint, both -100..100
/// (+temperature: warmer/orange, +tint: magenta, -tint: green). Normalised
/// so that grey keeps its luminance; (0, 0) gives exactly {1, 1, 1}.
[[nodiscard]] std::array<double, 3> whiteBalanceGains(double temperature, double tint) noexcept;

/// Blends `img` back towards `original` (same size): amount 0 keeps `img`,
/// 1 gives `original`. Straight alpha, blended in premultiplied space so
/// transparent pixels do not darken edges. Used by the "元画像との混合"
/// parameter shared by many effects.
void mixWithOriginal(RgbaImage& img, const RgbaImage& original, double amount);

/// Rec.709 luma of 8-bit values (0..255).
[[nodiscard]] inline double luma709(double r, double g, double b) noexcept
{
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

/// Approximate Gaussian blur (`passes` box passes per axis, 1..6; 3 is close
/// to a Gaussian, 1 is a plain box) with radii in image pixels.
/// When `expand` is set the image grows by the blur extent on each side
/// (transparent outside), otherwise edges are extended (clamped).
/// Returns the number of pixels added on the left/top (0 without expand).
/// Radii of the box passes blurImage uses for a radius (shared with the GPU version).
[[nodiscard]] std::vector<int> boxRadiiForBlur(double radius, int passes);

void blurImage(RgbaImage& img, double radiusX, double radiusY, bool expand, int* padX = nullptr, int* padY = nullptr,
               int passes = 3);

/// Unsharp mask: out = in + amount * (in - blur(in)). Pixels whose luma
/// differs from the blurred one by less than `threshold` (0..255) are kept.
void sharpenImage(RgbaImage& img, double amount, double radiusX, double radiusY, double threshold = 0.0);

/// Resamples with an affine map: the output pixel centre (x+0.5, y+0.5) is
/// read from source position (a*x' + b*y' + c, d*x' + e*y' + f) where x', y'
/// are those centre coordinates. Bilinear, premultiplied, transparent outside;
/// `nearest` copies the source pixel instead (no smoothing).
[[nodiscard]] RgbaImage resampleAffine(const RgbaImage& src, int outWidth, int outHeight, double a, double b,
                                       double c, double d, double e, double f, bool nearest = false);

} // namespace destiny::render
