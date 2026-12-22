// 部分ぼかし: blurs (or pixelates) only inside — or only outside — a
// circle / rectangle, with a soft edge. For hiding faces and plates, or
// drawing attention to one place.

#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace destiny::render::builtin {

namespace {

double scaleOf(double s)
{
    return s > 0 ? s : 1.0;
}

/// Pixelates the whole image in squares of `block` pixels (grid from the
/// top-left corner, premultiplied averages so transparent edges stay clean).
void pixelate(RgbaImage& img, int block)
{
    block = std::max(1, block);
    const int w = img.width, h = img.height;
    const int rows = (h + block - 1) / block;
    parallelFor(rows, 1, [&](int r0, int r1) {
        for (int r = r0; r < r1; ++r) {
            const int y0 = r * block, y1 = std::min(h, y0 + block);
            for (int x0 = 0; x0 < w; x0 += block) {
                const int x1 = std::min(w, x0 + block);
                double sr = 0, sg = 0, sb = 0, sa = 0;
                for (int y = y0; y < y1; ++y) {
                    const std::uint8_t* p = img.pixel(x0, y);
                    for (int x = x0; x < x1; ++x, p += 4) {
                        const double a = p[3];
                        sr += p[0] * a;
                        sg += p[1] * a;
                        sb += p[2] * a;
                        sa += a;
                    }
                }
                const double n = static_cast<double>((x1 - x0) * (y1 - y0));
                const std::uint8_t cr = sa > 0 ? to8(sr / sa) : 0, cg = sa > 0 ? to8(sg / sa) : 0,
                                   cb = sa > 0 ? to8(sb / sa) : 0, ca = to8(sa / n);
                for (int y = y0; y < y1; ++y) {
                    std::uint8_t* p = img.pixel(x0, y);
                    for (int x = x0; x < x1; ++x, p += 4) {
                        p[0] = cr;
                        p[1] = cg;
                        p[2] = cb;
                        p[3] = ca;
                    }
                }
            }
        }
    });
}

void partialBlurEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double sx = scaleOf(ctx.scaleX), sy = scaleOf(ctx.scaleY);
    const int shape = static_cast<int>(e.value("shape", 0)); // 円 / 四角形 / 角丸四角形
    const double hw = std::max(0.5, e.value("width", 300) * sx / 2);
    const double hh = std::max(0.5, e.value("height", 300) * sy / 2);
    const double cx = img.image.width / 2.0 + e.value("center.x") * sx;
    const double cy = img.image.height / 2.0 + e.value("center.y") * sy;
    const double rad = e.value("rotation", 0) * kPi / 180.0;
    const double cs = std::cos(rad), sn = std::sin(rad);
    const double round = std::clamp(e.value("roundness", 30) / 100.0, 0.0, 1.0) * std::min(hw, hh);
    const double feather = std::max(0.0, e.value("feather", 20) * std::min(sx, sy));
    const bool outside = static_cast<int>(e.value("area", 0)) == 1;
    const bool mosaic = static_cast<int>(e.value("method", 0)) == 1;
    const double strength = std::max(0.0, e.value("strength", 20));

    // The processed picture (same size: the edge is extended, nothing grows).
    RgbaImage processed = img.image;
    if (mosaic) {
        pixelate(processed, static_cast<int>(std::lround(std::max(1.0, strength * std::min(sx, sy)))));
    } else {
        blurImage(processed, strength * sx, strength * sy, false);
    }
    if (processed.width != img.image.width || processed.height != img.image.height) {
        return;
    }
    // Signed distance to the region (negative inside), in pixels.
    auto distance = [&](double x, double y) {
        const double dx = x - cx, dy = y - cy;
        const double px = dx * cs + dy * sn, py = -dx * sn + dy * cs;
        if (shape == 0) { // 円（楕円）
            return (std::hypot(px / hw, py / hh) - 1.0) * std::min(hw, hh);
        }
        const double r = shape == 2 ? round : 0.0;
        const double qx = std::abs(px) - (hw - r), qy = std::abs(py) - (hh - r);
        return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
    };
    const int w = img.image.width;
    parallelFor(img.image.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* o = img.image.pixel(0, y);
            const std::uint8_t* q = processed.pixel(0, y);
            for (int x = 0; x < w; ++x, o += 4, q += 4) {
                const double d = distance(x + 0.5, y + 0.5);
                // How much of the processed picture: 1 inside, soft edge centred on the outline.
                double k = feather > 0.5 ? std::clamp(0.5 - d / feather, 0.0, 1.0) : std::clamp(0.5 - d, 0.0, 1.0);
                if (feather > 0.5) {
                    k = k * k * (3 - 2 * k);
                }
                if (outside) {
                    k = 1.0 - k;
                }
                if (k <= 0.0) {
                    continue;
                }
                // Mix premultiplied, so blurred transparent edges do not darken.
                const double ao = o[3] / 255.0, aq = q[3] / 255.0;
                const double a = ao + (aq - ao) * k;
                for (int c = 0; c < 3; ++c) {
                    const double pc = o[c] * ao + (q[c] * aq - o[c] * ao) * k;
                    o[c] = a > 0 ? to8(pc / a) : 0;
                }
                o[3] = to8(a * 255.0);
            }
        }
    });
}

bool partialBlurIdentity(const model::Effect& e)
{
    return e.value("strength", 20) <= 0.0;
}

} // namespace

EffectDefinition definePartialBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kPartialBlur;
    d.info.name = "部分ぼかし";
    d.info.description = "円や四角形の範囲の中だけ（または外だけ）をぼかすかモザイクにします。顔やナンバーの隠し、"
                         "1 か所を目立たせる演出に。範囲の中心はプレビューでドラッグできます";
    d.info.category = model::EffectCategory::Blur;
    model::EffectParamInfo center = pointParam("center", "範囲の中心", -20000, 20000, 0, 0,
                                               "オブジェクトの中心から（キーフレームで動く物を追えます）");
    center.previewHandle = true;
    d.info.params = {
        choiceParam("method", "方法", {"ぼかし", "モザイク"}, 0),
        numberParam("strength", "強さ", 0, 1000, 20, 1, 0, "px", "ぼかしの半径／モザイクの一辺"),
        choiceParam("area", "ぼかす場所", {"範囲の中", "範囲の外"}, 0),
        choiceParam("shape", "範囲の形", {"円", "四角形", "角丸四角形"}, 0),
        center,
        numberParam("width", "範囲の幅", 1, 20000, 300, 1, 0, "px", {}, model::ParamUi::SpinBox),
        numberParam("height", "範囲の高さ", 1, 20000, 300, 1, 0, "px", {}, model::ParamUi::SpinBox),
        numberParam("rotation", "範囲の回転", -3600, 3600, 0, 1, 0, "°"),
        numberParam("roundness", "角の丸み", 0, 100, 30, 1, 0, "%", "角丸四角形の角"),
        numberParam("feather", "境界のぼかし", 0, 2000, 20, 1, 0, "px", "範囲の縁をなじませる幅（0 でくっきり）"),
    };
    d.video = makeProcessor(&partialBlurEffect, &partialBlurIdentity);
    return d;
}

} // namespace destiny::render::builtin
