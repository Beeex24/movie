#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <cmath>
#include <vector>

namespace destiny::render::builtin {

namespace {

/// Gaussian-like blur (three box passes of radius r, clamped edges) of a float plane.
void blurPlane(std::vector<float>& v, int w, int h, int r)
{
    if (r <= 0) {
        return;
    }
    auto pass = [&](bool horizontal) {
        const int lines = horizontal ? h : w;
        const int len = horizontal ? w : h;
        parallelFor(lines, 8, [&](int l0, int l1) {
            std::vector<float> src(sz(len));
            for (int l = l0; l < l1; ++l) {
                auto idx = [&](int i) { return horizontal ? sz(l) * sz(w) + sz(i) : sz(i) * sz(w) + sz(l); };
                for (int i = 0; i < len; ++i) {
                    src[sz(i)] = v[idx(i)];
                }
                double sum = 0;
                for (int i = -r; i <= r; ++i) {
                    sum += src[sz(std::clamp(i, 0, len - 1))];
                }
                for (int i = 0; i < len; ++i) {
                    v[idx(i)] = static_cast<float>(sum / (2 * r + 1));
                    sum += src[sz(std::min(i + r + 1, len - 1))] - src[sz(std::max(i - r, 0))];
                }
            }
        });
    };
    for (int k = 0; k < 3; ++k) {
        pass(true);
        pass(false);
    }
}

void edgeEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    RgbaImage& im = img.image;
    const int w = im.width;
    const int h = im.height;
    if (w < 3 || h < 3) {
        return;
    }
    // Height map: brightness where the object is (so text and shapes get a rim too).
    std::vector<float> hm(sz(w) * sz(h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = im.pixel(x, y);
            hm[sz(y) * sz(w) + sz(x)] = static_cast<float>(luma709(p[0], p[1], p[2]) * p[3] / 255.0);
        }
    }
    const double radius = e.value("radius", 2) * (ctx.scaleX + ctx.scaleY) / 2.0;
    const int boxRadius = static_cast<int>(std::lround(std::max(0.0, radius) / 2.0));
    blurPlane(hm, w, h, boxRadius);
    // The steepest slope of a full step after three box passes of width
    // 2r+1 is about 0.75 / (2r+1) of the step: scale so that a full-contrast
    // edge gives about 255 whatever the radius.
    const double norm = (2.0 * boxRadius + 1.0) / 0.75 * e.value("strength", 100) / 100.0;
    const double threshold = e.value("threshold", 10) * 2.55;
    const int mode = static_cast<int>(e.value("mode", 0));
    const double a = e.value("angle", -135) * kPi / 180.0;
    const double lx = std::cos(a); // towards the light
    const double ly = std::sin(a);
    parallelFor(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                std::uint8_t* p = im.pixel(x, y);
                if (p[3] == 0) {
                    continue;
                }
                const auto H = [&](int xx, int yy) {
                    return hm[sz(std::clamp(yy, 0, h - 1)) * sz(w) + sz(std::clamp(xx, 0, w - 1))];
                };
                const double gx = (H(x + 1, y) - H(x - 1, y)) * 0.5 * norm;
                const double gy = (H(x, y + 1) - H(x, y - 1)) * 0.5 * norm;
                if (mode == 0) {
                    // Raised edge: slopes facing the light get brighter, the others darker.
                    double shade = -(gx * lx + gy * ly) * 0.6; // softer than an outline
                    const double mag = std::abs(shade);
                    if (mag <= threshold) {
                        continue;
                    }
                    shade = (mag - threshold) * (shade > 0 ? 1.0 : -1.0);
                    for (int c = 0; c < 3; ++c) {
                        p[c] = to8(p[c] + shade);
                    }
                    continue;
                }
                const double m = std::max(0.0, std::hypot(gx, gy) - threshold);
                if (mode == 1) { // outline only: white lines on black
                    p[0] = p[1] = p[2] = to8(m);
                } else { // emphasise: dark lines over the picture
                    for (int c = 0; c < 3; ++c) {
                        p[c] = to8(p[c] - m);
                    }
                }
            }
        }
    });
}

bool edgeIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 && static_cast<int>(e.value("mode", 0)) != 1;
}

} // namespace

EffectDefinition defineEdge()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kEdge;
    d.info.name = "凸エッジ";
    d.info.description = "輪郭を浮き上がらせたり（立体）、輪郭だけを取り出したり、輪郭を強調したりします。文字や図形の縁にも使えます";
    d.info.category = model::EffectCategory::Blur;
    d.info.params = {
        numberParam("strength", "強度", 0, 400, 100, 5, 0, "%", "効果の強さ"),
        numberParam("radius", "半径", 0, 50, 2, 0.5, 1, "px", "輪郭の幅（立体のときは盛り上がりの幅）"),
        numberParam("threshold", "閾値", 0, 100, 10, 1, 0, "%", "これより弱い輪郭は無視します（細かな模様やノイズを消す）"),
        choiceParam("mode", "表示方式", {"凸エッジ（立体）", "輪郭のみ", "輪郭を強調"}, 0,
                    "凸エッジ：光が当たったように縁を立体的に。輪郭のみ：黒地に白い線。輪郭を強調：元の画像に暗い線を重ねる"),
        numberParam("angle", "光の角度", -180, 180, -135, 1, 0, "°", "凸エッジで光が来る方向。0° で右、−90° で上、−135° で左上から"),
    };
    d.video = makeProcessor(&edgeEffect, &edgeIdentity);
    return d;
}

} // namespace destiny::render::builtin
