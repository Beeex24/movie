#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

double wrap(double v, double period)
{
    const double r = std::fmod(v, period);
    return r < 0 ? r + period : r;
}

void imageLoopEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const RgbaImage& src = img.image;
    const int w = src.width;
    const int h = src.height;
    if (w <= 0 || h <= 0) {
        return;
    }
    const int nx = std::max(1, static_cast<int>(e.value("countX", 3)));
    const int ny = std::max(1, static_cast<int>(e.value("countY", 1)));
    const double gapX = std::max(0.0, e.value("spacing", 0) * ctx.scaleX);
    const double gapY = std::max(0.0, e.value("spacing", 0) * ctx.scaleY);
    const double tileW = w + gapX;
    const double tileH = h + gapY;
    const int ow = static_cast<int>(std::lround(nx * tileW - gapX));
    const int oh = static_cast<int>(std::lround(ny * tileH - gapY));
    if (ow > kMaxSide || oh > kMaxSide || ow <= 0 || oh <= 0) {
        return;
    }
    // Scrolling: the pattern moves by speed x time and wraps around (a seamless loop).
    const double sx = e.value("speed.x") * ctx.localSeconds * ctx.scaleX;
    const double sy = e.value("speed.y") * ctx.localSeconds * ctx.scaleY;
    const double fade = std::max(0.0, e.value("fade", 0) * (ctx.scaleX + ctx.scaleY) / 2.0);

    // Premultiplied source pixel at integer tile coordinates (gaps are empty).
    auto texel = [&](double tx, double ty, double out[4]) {
        const auto ix = static_cast<int>(std::floor(wrap(tx, tileW)));
        const auto iy = static_cast<int>(std::floor(wrap(ty, tileH)));
        if (ix >= w || iy >= h || ix < 0 || iy < 0) {
            out[0] = out[1] = out[2] = out[3] = 0.0;
            return;
        }
        const std::uint8_t* p = src.pixel(ix, iy);
        const double a = p[3];
        out[0] = p[0] * a;
        out[1] = p[1] * a;
        out[2] = p[2] * a;
        out[3] = a;
    };
    RgbaImage out(ow, oh, 0, 0, 0, 0);
    parallelFor(oh, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < ow; ++x) {
                // Bilinear in the wrapped pattern (smooth sub-pixel scrolling).
                const double u = x - sx;
                const double v = y - sy;
                const double fu = std::floor(u);
                const double fv = std::floor(v);
                const double ax = u - fu;
                const double ay = v - fv;
                double c00[4];
                double c10[4];
                double c01[4];
                double c11[4];
                texel(fu, fv, c00);
                texel(fu + 1, fv, c10);
                texel(fu, fv + 1, c01);
                texel(fu + 1, fv + 1, c11);
                double s[4];
                for (int k = 0; k < 4; ++k) {
                    s[k] = (c00[k] * (1 - ax) + c10[k] * ax) * (1 - ay) + (c01[k] * (1 - ax) + c11[k] * ax) * ay;
                }
                if (fade > 0.0) { // soft outer edges
                    const double dist = std::min({x + 0.5, ow - x - 0.5, y + 0.5, oh - y - 0.5});
                    const double t = std::clamp(dist / fade, 0.0, 1.0);
                    const double m = t * t * (3.0 - 2.0 * t);
                    for (double& v4 : s) {
                        v4 *= m;
                    }
                }
                if (s[3] < 0.5) {
                    continue;
                }
                std::uint8_t* d = out.pixel(x, y);
                d[0] = to8(s[0] / s[3]);
                d[1] = to8(s[1] / s[3]);
                d[2] = to8(s[2] / s[3]);
                d[3] = to8(s[3]);
            }
        }
    });
    img.image = std::move(out);
}

bool imageLoopIdentity(const model::Effect& e)
{
    return e.value("countX", 3) <= 1 && e.value("countY", 1) <= 1 && e.value("speed.x") == 0.0 &&
           e.value("speed.y") == 0.0 && e.value("fade", 0) <= 0.0;
}

} // namespace

EffectDefinition defineImageLoop()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kImageLoop;
    d.info.name = "画像ループ";
    d.info.description = "画像を縦横に繰り返して並べ、速度を設定すると時間とともに流れ続けます（背景のスクロールなど）";
    d.info.category = model::EffectCategory::Staging;
    auto speed = pointParam("speed", "速度", -10000, 10000, 0, 0, "1 秒に流れる距離（X・Y）。端まで行くと反対側から続きます");
    speed.unit = "px/秒";
    d.info.params = {
        intParam("countX", "横の繰り返し回数", 1, 100, 3, "横に並べる数"),
        intParam("countY", "縦の繰り返し回数", 1, 100, 1, "縦に並べる数"),
        numberParam("spacing", "繰り返し間隔", 0, 4000, 0, 1, 0, "px", "並べた画像どうしのすき間"),
        speed,
        numberParam("fade", "フェード", 0, 2000, 0, 1, 0, "px", "並べた全体の外側の縁をぼかす幅"),
    };
    d.video = makeProcessor(&imageLoopEffect, &imageLoopIdentity);
    return d;
}

} // namespace destiny::render::builtin
