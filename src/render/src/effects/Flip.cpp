// 反転 (AviUtl's 反転 filter): 上下反転, 左右反転, 輝度反転, 色相反転, 透明度反転.

#include "BuiltinEffects.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace destiny::render::builtin {

namespace {

std::uint8_t clamp8(double v)
{
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

void flipEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    RgbaImage& im = img.image;
    const int w = im.width;
    const int h = im.height;
    // Mirroring: around the centre of the object's picture (where it is stays).
    if (e.value("horizontal", 0) >= 0.5) {
        parallelFor(h, 32, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < w / 2; ++x) {
                    std::uint8_t* a = im.pixel(x, y);
                    std::uint8_t* b = im.pixel(w - 1 - x, y);
                    for (int k = 0; k < 4; ++k) {
                        std::swap(a[k], b[k]);
                    }
                }
            }
        });
    }
    if (e.value("vertical", 0) >= 0.5) {
        const auto row = sz(w) * 4;
        parallelFor(h / 2, 32, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                std::swap_ranges(im.pixel(0, y), im.pixel(0, y) + row, im.pixel(0, h - 1 - y));
            }
        });
    }
    // Colours (BT.601 luminance): brightness inverted with the colour kept, or
    // the colour turned to its opposite with the brightness kept.
    const bool luma = e.value("luminance", 0) >= 0.5;
    const bool hue = e.value("hue", 0) >= 0.5;
    if (luma || hue) {
        forEachVisiblePixel(im, [&](std::uint8_t* p) {
            double r = p[0], g = p[1], b = p[2];
            if (hue) { // chroma -> -chroma: c' = 2Y - c
                const double y = 0.299 * r + 0.587 * g + 0.114 * b;
                r = 2 * y - r;
                g = 2 * y - g;
                b = 2 * y - b;
            }
            if (luma) { // Y -> 255 - Y, chroma kept: c' = c + 255 - 2Y
                const double y = 0.299 * r + 0.587 * g + 0.114 * b;
                const double d = 255.0 - 2.0 * y;
                r += d;
                g += d;
                b += d;
            }
            p[0] = clamp8(r);
            p[1] = clamp8(g);
            p[2] = clamp8(b);
        });
    }
    // Transparency: every pixel (fully transparent ones become opaque, in their colour).
    if (e.value("alpha", 0) >= 0.5) {
        const auto count = static_cast<int>(im.pixels.size() / 4);
        parallelFor(count, 16384, [&](int p0, int p1) {
            for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
                im.pixels[i + 3] = static_cast<std::uint8_t>(255 - im.pixels[i + 3]);
            }
        });
    }
}

bool flipIdentity(const model::Effect& e)
{
    for (const char* key : {"vertical", "horizontal", "luminance", "hue", "alpha"}) {
        if (e.value(key, 0) >= 0.5) {
            return false;
        }
    }
    return true;
}

} // namespace

EffectDefinition defineFlip()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kFlip;
    d.info.name = "反転";
    d.info.description = "上下・左右の反転（鏡像）と、輝度・色相・透明度の反転。オブジェクトの絵の中心を軸に反転します";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        boolParam("vertical", "上下反転", false),
        boolParam("horizontal", "左右反転", true),
        boolParam("luminance", "輝度反転", false, "明るさだけを反転し、色合いはそのまま"),
        boolParam("hue", "色相反転", false, "色合いを反対の色にし、明るさはそのまま"),
        boolParam("alpha", "透明度反転", false, "透明な所を不透明に、不透明な所を透明にします"),
    };
    d.video = makeProcessor(&flipEffect, &flipIdentity);
    return d;
}

} // namespace destiny::render::builtin
