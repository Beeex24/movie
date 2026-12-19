#pragma once

// Small colour helpers shared by the colour effects (render-internal).

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace destiny::render::builtin {

/// Components of a 0xRRGGBBAA colour as 0..255 doubles.
struct Rgb {
    double r = 0;
    double g = 0;
    double b = 0;
};

inline Rgb rgbOf(double rgba) noexcept
{
    const auto v = static_cast<std::uint32_t>(rgba);
    return {static_cast<double>((v >> 24) & 0xFFu), static_cast<double>((v >> 16) & 0xFFu),
            static_cast<double>((v >> 8) & 0xFFu)};
}

/// HSV with h in degrees [0, 360), s and v in 0..1.
struct Hsv {
    double h = 0;
    double s = 0;
    double v = 0;
};

inline Hsv toHsv(double r, double g, double b) noexcept
{
    r /= 255.0;
    g /= 255.0;
    b /= 255.0;
    const double mx = std::max({r, g, b});
    const double mn = std::min({r, g, b});
    const double d = mx - mn;
    Hsv out;
    out.v = mx;
    out.s = mx > 0 ? d / mx : 0.0;
    if (d > 0) {
        if (mx == r) {
            out.h = 60.0 * std::fmod((g - b) / d, 6.0);
        } else if (mx == g) {
            out.h = 60.0 * ((b - r) / d + 2.0);
        } else {
            out.h = 60.0 * ((r - g) / d + 4.0);
        }
        if (out.h < 0) {
            out.h += 360.0;
        }
    }
    return out;
}

/// Back to 0..255.
inline Rgb fromHsv(Hsv c) noexcept
{
    double h = std::fmod(c.h, 360.0);
    if (h < 0) {
        h += 360.0;
    }
    const double s = std::clamp(c.s, 0.0, 1.0);
    const double v = std::clamp(c.v, 0.0, 1.0);
    const double chroma = v * s;
    const double x = chroma * (1.0 - std::abs(std::fmod(h / 60.0, 2.0) - 1.0));
    const double m = v - chroma;
    double r = 0;
    double g = 0;
    double b = 0;
    switch (static_cast<int>(h / 60.0)) {
    case 0: r = chroma; g = x; break;
    case 1: r = x; g = chroma; break;
    case 2: g = chroma; b = x; break;
    case 3: g = x; b = chroma; break;
    case 4: r = x; b = chroma; break;
    default: r = chroma; b = x; break;
    }
    return {(r + m) * 255.0, (g + m) * 255.0, (b + m) * 255.0};
}

/// Shortest distance between two hues, 0..180.
inline double hueDistance(double a, double b) noexcept
{
    const double d = std::fmod(std::abs(a - b), 360.0);
    return d > 180.0 ? 360.0 - d : d;
}

/// 1 inside `inner`, 0 beyond `inner + soft`, smooth in between.
inline double softInside(double distance, double inner, double soft) noexcept
{
    if (distance <= inner) {
        return 1.0;
    }
    if (soft <= 0.0 || distance >= inner + soft) {
        return 0.0;
    }
    const double t = 1.0 - (distance - inner) / soft;
    return t * t * (3.0 - 2.0 * t);
}

inline std::uint8_t to8(double v) noexcept
{
    return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0) + 0.5);
}

} // namespace destiny::render::builtin
