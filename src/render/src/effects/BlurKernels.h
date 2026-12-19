#pragma once

// Sampling blurs shared by the blur effects (render-internal): along a line
// (motion / directional blur), towards a centre (radial blur) and over a
// disc (lens blur). All work in premultiplied float so that transparent
// pixels never darken the result.

#include "destiny/core/Image.h"

#include <vector>

namespace destiny::render::builtin {

/// Premultiplied float image: r, g, b = colour * alpha / 255, a = alpha (0..255).
struct PremulImage {
    int width = 0;
    int height = 0;
    std::vector<float> v;

    /// Copies `src` into a canvas grown by padX / padY on each side (transparent).
    static PremulImage from(const RgbaImage& src, int padX = 0, int padY = 0);
    [[nodiscard]] RgbaImage toRgba() const;

    /// Bilinear sample at a continuous position (pixel centres at i + 0.5).
    /// Outside: transparent, or the nearest edge pixel when `clampEdges`.
    void sample(double x, double y, bool clampEdges, float out[4]) const;
    [[nodiscard]] const float* at(int x, int y) const { return v.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4; }
    [[nodiscard]] float* at(int x, int y) { return v.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4; }
};

/// Where the smear goes relative to the direction vector.
enum class SmearMode { Both, Forward, Backward };
[[nodiscard]] SmearMode smearModeFromChoice(double choice) noexcept;

/// Averages `samples` points along (dx, dy) (image pixels) for every pixel,
/// `passes` times with the step shrinking each pass (so 16 samples x 2
/// passes behave like 256). In place; the canvas size is unchanged (pad first
/// with PremulImage::from to keep the smear).
void lineBlur(PremulImage& img, double dx, double dy, SmearMode mode, int samples, int passes);

/// Zoom blur towards / away from (cx, cy) (image pixels). `strength` is the
/// streak length as a fraction of the distance to the centre (0..1). Inside
/// `innerRadius` (pixels) the blur fades in from the centre.
void radialBlur(PremulImage& img, double cx, double cy, double strength, double innerRadius, SmearMode mode,
                int samples, int passes);

/// Lens (bokeh) blur: average over a disc of `radius` pixels using `samples`
/// points (golden-angle spiral). `highlight` (0..1) gives bright pixels more
/// weight, so highlights bloom into round shapes like a camera lens.
void lensBlur(PremulImage& img, double radius, int samples, double highlight, bool clampEdges);

} // namespace destiny::render::builtin
