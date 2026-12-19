#include "LightCommon.h"

#include "ColorMath.h"

namespace destiny::render::builtin {

void addLight(RgbaImage& base, const RgbaImage& light, double amount)
{
    if (base.width != light.width || base.height != light.height || amount <= 0.0) {
        return;
    }
    const auto k = static_cast<float>(amount);
    parallelFor(static_cast<int>(base.pixels.size() / 4), 16384, [&](int p0, int p1) {
        for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
            std::uint8_t* b = &base.pixels[i];
            const std::uint8_t* l = &light.pixels[i];
            if (l[3] == 0) {
                continue;
            }
            const float ab = b[3] / 255.0f;
            const float al = l[3] / 255.0f * k;
            // Coverage: union of the object and the (scaled) light.
            const float a = std::min(1.0f, ab + al * (1.0f - ab));
            if (a <= 0.0f) {
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                // Premultiplied add, never brighter than full white at this coverage.
                const float pc = std::min(a, b[c] / 255.0f * ab + l[c] / 255.0f * al);
                b[c] = to8(pc / a * 255.0);
            }
            b[3] = to8(a * 255.0);
        }
    });
}

RgbaImage brightPart(const RgbaImage& img, double threshold, std::uint32_t tintRgba, bool solid)
{
    const Rgb tint = rgbOf(static_cast<double>(tintRgba));
    RgbaImage out(img.width, img.height, 0, 0, 0, 0);
    const double range = std::max(1.0, 255.0 - threshold);
    parallelFor(img.height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* s = img.pixel(0, y);
            std::uint8_t* d = out.pixel(0, y);
            for (int x = 0; x < img.width; ++x, s += 4, d += 4) {
                if (s[3] == 0) {
                    continue;
                }
                const double y709 = luma709(s[0], s[1], s[2]);
                const double m = threshold <= 0.0 ? 1.0 : std::clamp((y709 - threshold) / range, 0.0, 1.0);
                if (m <= 0.0) {
                    continue;
                }
                if (solid) {
                    d[0] = to8(tint.r);
                    d[1] = to8(tint.g);
                    d[2] = to8(tint.b);
                } else {
                    d[0] = to8(s[0] * tint.r / 255.0);
                    d[1] = to8(s[1] * tint.g / 255.0);
                    d[2] = to8(s[2] * tint.b / 255.0);
                }
                d[3] = to8(s[3] * m);
            }
        }
    });
    return out;
}

} // namespace destiny::render::builtin
