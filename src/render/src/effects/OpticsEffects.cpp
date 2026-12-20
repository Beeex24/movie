// レンズフレア, ブルーム, 色収差.

#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace destiny::render::builtin {

namespace {

double scaleOf(double s)
{
    return s > 0 ? s : 1.0;
}

/// Adds light (premultiplied RGB, 0..n, one triple per pixel of `base`)
/// onto the straight-alpha image: colours add up, coverage becomes the
/// union of the object and the light (whose coverage is its brightest channel).
void addLightBuffer(RgbaImage& base, const std::vector<float>& light)
{
    parallelFor(base.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* b = base.pixel(0, y);
            const float* l = light.data() + sz(y) * sz(base.width) * 3;
            for (int x = 0; x < base.width; ++x, b += 4, l += 3) {
                const float lm = std::max({l[0], l[1], l[2]});
                if (lm <= 0.0f) {
                    continue;
                }
                const float ab = b[3] / 255.0f;
                const float al = std::min(1.0f, lm);
                const float a = std::min(1.0f, ab + al * (1.0f - ab));
                for (int c = 0; c < 3; ++c) {
                    const float pc = std::min(a, b[c] / 255.0f * ab + l[c]);
                    b[c] = to8(pc / a * 255.0);
                }
                b[3] = to8(a * 255.0);
            }
        }
    });
}

// ---- レンズフレア ------------------------------------------------------------------------

struct Ghost {
    double t;      ///< position on the line flare -> centre (1 = centre, 2 = mirrored)
    double radius; ///< x image diagonal
    double r, g, b;
    double strength;
    int shape; ///< 0 disc, 1 ring, 2 hexagon
};

const std::vector<Ghost>& ghostsOf(int kind)
{
    static const std::vector<Ghost> zoom = {
        {0.25, 0.010, 1.0, 0.6, 0.2, 0.30, 0}, {0.45, 0.028, 0.4, 1.0, 0.5, 0.10, 0},
        {0.62, 0.016, 0.3, 0.5, 1.0, 0.16, 0}, {0.85, 0.050, 0.9, 0.5, 1.0, 0.06, 1},
        {1.15, 0.012, 1.0, 0.8, 0.3, 0.22, 0}, {1.35, 0.070, 0.4, 0.8, 1.0, 0.05, 0},
        {1.55, 0.020, 1.0, 0.4, 0.6, 0.14, 0}, {1.90, 0.110, 0.5, 1.0, 0.6, 0.05, 1},
        {2.20, 0.035, 0.6, 0.6, 1.0, 0.09, 0},
    };
    static const std::vector<Ghost> prime35 = {
        {0.40, 0.020, 0.6, 1.0, 0.6, 0.14, 2}, {0.70, 0.012, 1.0, 0.7, 0.3, 0.20, 2},
        {1.25, 0.040, 0.5, 0.6, 1.0, 0.10, 2}, {1.60, 0.022, 1.0, 0.5, 0.8, 0.14, 2},
        {2.05, 0.060, 0.4, 0.9, 0.9, 0.07, 2},
    };
    static const std::vector<Ghost> prime105 = {
        {0.55, 0.030, 1.0, 0.7, 0.4, 0.08, 0}, {1.30, 0.018, 0.6, 0.8, 1.0, 0.12, 0},
        {1.80, 0.090, 0.7, 0.6, 1.0, 0.04, 1},
    };
    return kind == 1 ? prime35 : kind == 2 ? prime105 : zoom;
}

void lensFlareEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const int w = img.image.width, h = img.image.height;
    const double sx = scaleOf(ctx.scaleX), sy = scaleOf(ctx.scaleY);
    const double fx = w / 2.0 + e.value("center.x", -300) * sx;
    const double fy = h / 2.0 + e.value("center.y", -200) * sy;
    const double ox = w / 2.0, oy = h / 2.0;
    const double bright = std::max(0.0, e.value("brightness", 100) / 100.0);
    const double diag = std::hypot(w, h) * std::max(0.05, e.value("size", 100) / 100.0);
    const int kind = static_cast<int>(e.value("kind", 0));
    const Rgb tint = rgbOf(e.value("color", static_cast<double>(0xFFFFFFFFu)));
    const double tr = tint.r / 255.0, tg = tint.g / 255.0, tb = tint.b / 255.0;
    const double rays = kind == 1 ? 12 : kind == 0 ? 6 : 0;
    const double sigmaCore = diag * (kind == 2 ? 0.020 : 0.010);
    const double sigmaGlow = diag * (kind == 2 ? 0.16 : 0.09);
    const double ringR = diag * (kind == 1 ? 0.14 : 0.20);
    const std::vector<Ghost>& ghosts = ghostsOf(kind);
    const RgbaImage original = e.value("mix", 0) > 0 ? img.image : RgbaImage();
    std::vector<float> light(sz(w) * sz(h) * 3, 0.0f);
    parallelFor(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float* l = light.data() + sz(y) * sz(w) * 3;
            for (int x = 0; x < w; ++x, l += 3) {
                const double px = x + 0.5 - fx, py = y + 0.5 - fy;
                const double r = std::hypot(px, py);
                double cr = 0, cg = 0, cb = 0;
                // Hot core and its warm glow.
                const double core = std::exp(-(r * r) / (2 * sigmaCore * sigmaCore));
                const double glow = 0.35 * std::exp(-(r * r) / (2 * sigmaGlow * sigmaGlow));
                cr += core + glow * 1.0;
                cg += core + glow * 0.85;
                cb += core + glow * 0.65;
                // Star rays.
                if (rays > 0) {
                    const double a = std::atan2(py, px);
                    const double ray = std::pow(std::abs(std::cos(a * rays / 2)), kind == 1 ? 120.0 : 60.0) *
                                       std::exp(-r / (diag * 0.12)) * 0.6;
                    cr += ray;
                    cg += ray * 0.95;
                    cb += ray * 0.9;
                }
                // Anamorphic streak of the zoom lens.
                if (kind == 0) {
                    const double s = std::exp(-(py * py) / (2 * std::pow(sigmaCore * 0.35, 2))) *
                                     std::exp(-std::abs(px) / (diag * 0.25)) * 0.45;
                    cr += s * 0.6;
                    cg += s * 0.8;
                    cb += s * 1.0;
                }
                // Faint rainbow halo.
                {
                    const double d = (r - ringR) / (diag * 0.012);
                    const double ring = std::exp(-d * d) * (kind == 2 ? 0.05 : 0.09);
                    const double hue = std::clamp((r - ringR) / (diag * 0.024) + 0.5, 0.0, 1.0);
                    cr += ring * (1.0 - hue * 0.6);
                    cg += ring * (0.6 + 0.4 * std::sin(hue * kPi));
                    cb += ring * (0.4 + 0.6 * hue);
                }
                // Ghosts on the line through the image centre.
                for (const Ghost& g : ghosts) {
                    const double gx = fx + (ox - fx) * g.t, gy = fy + (oy - fy) * g.t;
                    const double dx = x + 0.5 - gx, dy = y + 0.5 - gy;
                    const double rad = g.radius * diag;
                    double v = 0;
                    if (g.shape == 1) {
                        const double d = (std::hypot(dx, dy) - rad) / (rad * 0.12 + 0.5);
                        v = std::exp(-d * d);
                    } else {
                        double d;
                        if (g.shape == 2) {
                            const double ax = std::abs(dx), ay = std::abs(dy);
                            d = std::max(ax * 0.8660254 + ay * 0.5, ay);
                        } else {
                            d = std::hypot(dx, dy);
                        }
                        const double t = std::clamp((rad - d) / (rad * 0.25 + 0.5), 0.0, 1.0);
                        v = t * t * (3 - 2 * t) * (0.6 + 0.4 * std::clamp(d / std::max(rad, 1e-6), 0.0, 1.0));
                    }
                    cr += v * g.r * g.strength;
                    cg += v * g.g * g.strength;
                    cb += v * g.b * g.strength;
                }
                l[0] = static_cast<float>(cr * tr * bright);
                l[1] = static_cast<float>(cg * tg * bright);
                l[2] = static_cast<float>(cb * tb * bright);
            }
        }
    });
    addLightBuffer(img.image, light);
    if (!original.empty()) {
        applyMix(img, original, e);
    }
}

bool lensFlareIdentity(const model::Effect& e)
{
    return e.value("brightness", 100) <= 0.0 || fullyMixed(e);
}

// ---- ブルーム ----------------------------------------------------------------------------

void bloomEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double threshold = std::clamp(e.value("threshold", 70) / 100.0, 0.0, 1.0);
    const double knee = std::max(1e-4, std::clamp(e.value("knee", 30) / 100.0, 0.0, 1.0) * 0.5);
    const double intensity = std::max(0.0, e.value("intensity", 100) / 100.0);
    const double radius = std::max(0.5, e.value("radius", 60));
    int levels = std::clamp(static_cast<int>(e.value("levels", 5)), 1, 8);
    if (ctx.draft) {
        levels = std::min(levels, 3);
    }
    const Rgb tint = rgbOf(e.value("color", static_cast<double>(0xFFFFFFFFu)));
    // The bright part, with a soft knee around the threshold (the curve used
    // by game engines): no hard edge where pixels start to glow.
    RgbaImage bright(img.image.width, img.image.height, 0, 0, 0, 0);
    parallelFor(img.image.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* s = img.image.pixel(0, y);
            std::uint8_t* d = bright.pixel(0, y);
            for (int x = 0; x < img.image.width; ++x, s += 4, d += 4) {
                if (s[3] == 0) {
                    continue;
                }
                const double l = std::max({s[0], s[1], s[2]}) / 255.0;
                double soft = std::clamp(l - threshold + knee, 0.0, 2 * knee);
                soft = soft * soft / (4 * knee);
                const double k = std::max(soft, l - threshold) / std::max(l, 1e-4);
                if (k <= 0) {
                    continue;
                }
                d[0] = to8(s[0] * k * tint.r / 255.0);
                d[1] = to8(s[1] * k * tint.g / 255.0);
                d[2] = to8(s[2] * k * tint.b / 255.0);
                d[3] = s[3];
            }
        }
    });
    // Largest blur first: it decides how far the picture grows.
    const double rx = radius * scaleOf(ctx.scaleX), ry = radius * scaleOf(ctx.scaleY);
    RgbaImage widest = bright;
    int padX = 0, padY = 0;
    blurImage(widest, rx, ry, true, &padX, &padY);
    const RgbaImage padded = padImage(bright, padX, padY);
    if (widest.width != padded.width || widest.height != padded.height) {
        return; // blur refused (too large)
    }
    img.image = padImage(img.image, padX, padY);
    std::vector<float> light(sz(padded.width) * sz(padded.height) * 3, 0.0f);
    const auto weight = static_cast<float>(intensity / levels * 2.5);
    auto accumulate = [&](const RgbaImage& layer) {
        parallelFor(layer.height, 16, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const std::uint8_t* s = layer.pixel(0, y);
                float* l = light.data() + sz(y) * sz(layer.width) * 3;
                for (int x = 0; x < layer.width; ++x, s += 4, l += 3) {
                    const float a = s[3] / 255.0f * weight / 255.0f;
                    l[0] += s[0] * a;
                    l[1] += s[1] * a;
                    l[2] += s[2] * a;
                }
            }
        });
    };
    accumulate(widest);
    for (int i = 1; i < levels; ++i) {
        const double f = std::pow(0.5, i);
        RgbaImage layer = padded;
        blurImage(layer, rx * f, ry * f, false);
        accumulate(layer);
    }
    addLightBuffer(img.image, light);
}

bool bloomIdentity(const model::Effect& e)
{
    return e.value("intensity", 100) <= 0.0;
}

// ---- 色収差 ------------------------------------------------------------------------------

void chromaticEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double sx = scaleOf(ctx.scaleX), sy = scaleOf(ctx.scaleY);
    const int mode = static_cast<int>(e.value("mode", 0));
    const double amount = e.value("amount", 8);
    const double angle = e.value("angle", 0) * kPi / 180.0;
    const double w0 = img.image.width, h0 = img.image.height;
    // Keeping the size (the default, for full-frame video) reads the edge
    // pixels beyond the border; spilling out (for text and shapes) grows the
    // picture so the colours can fringe outside it.
    const bool spill = e.value("expand", 0) >= 0.5;
    const double reach = std::abs(amount) * std::max(sx, sy);
    const int pad = spill ? static_cast<int>(std::ceil(reach * (mode == 0 ? 1.5 : 1.0))) + 1 : 0;
    const bool clampEdges = !spill;
    const PremulImage src = PremulImage::from(img.image, pad, pad);
    PremulImage out = src;
    const double cx = src.width / 2.0 + e.value("center.x") * sx;
    const double cy = src.height / 2.0 + e.value("center.y") * sy;
    const double halfDiag = std::max(1.0, std::hypot(w0, h0) / 2);
    const double dirX = std::cos(angle) * amount * sx, dirY = std::sin(angle) * amount * sy;
    parallelFor(src.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < src.width; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                double dx = dirX, dy = dirY;
                if (mode == 0) { // 放射状: grows towards the edges like a lens
                    dx = (px - cx) / halfDiag * amount * sx;
                    dy = (py - cy) / halfDiag * amount * sy;
                }
                float r[4], g[4], b[4];
                src.sample(px - dx, py - dy, clampEdges, r);
                src.sample(px, py, clampEdges, g);
                src.sample(px + dx, py + dy, clampEdges, b);
                float* o = out.at(x, y);
                o[0] = r[0];
                o[1] = g[1];
                o[2] = b[2];
                o[3] = std::max({r[3], g[3], b[3]});
            }
        }
    });
    img.image = out.toRgba();
}

bool chromaticIdentity(const model::Effect& e)
{
    return std::abs(e.value("amount", 8)) < 1e-9;
}

} // namespace

EffectDefinition defineLensFlare()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kLensFlare;
    d.info.name = "レンズフレア";
    d.info.description = "強い光がレンズに入ったときの光芒・光の輪・ゴーストを描き足します。光源はプレビューでドラッグできます";
    d.info.category = model::EffectCategory::Light;
    model::EffectParamInfo center = pointParam("center", "光源の位置", -20000, 20000, -300, -200, "絵の中心から");
    center.previewHandle = true;
    d.info.params = {
        center,
        choiceParam("kind", "レンズの種類", {"50-300mm ズーム", "35mm プライム", "105mm プライム"}, 0),
        numberParam("brightness", "明るさ", 0, 300, 100, 1, 0, "%"),
        numberParam("size", "大きさ", 5, 500, 100, 1, 0, "%", "光芒・ゴーストの大きさ（絵の対角線が 100%）"),
        colorParam("color", "色", 0xFFFFFFFFu, "光に掛ける色"),
        mixParam(),
    };
    d.video = makeProcessor(&lensFlareEffect, &lensFlareIdentity);
    return d;
}

EffectDefinition defineBloom()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kBloom;
    d.info.name = "ブルーム";
    d.info.description = "明るい部分を、大小いくつもの広がりのにじみで光らせます（しきい値はなめらかに効きます）。"
                         "光の分だけ画像が広がります";
    d.info.category = model::EffectCategory::Light;
    d.info.params = {
        numberParam("threshold", "しきい値", 0, 100, 70, 1, 0, "%", "これより明るい部分が光ります"),
        numberParam("knee", "しきい値のなめらかさ", 0, 100, 30, 1, 0, "%"),
        numberParam("intensity", "強さ", 0, 1000, 100, 5, 0, "%"),
        numberParam("radius", "半径", 1, 2000, 60, 1, 0, "px", "いちばん広いにじみの半径"),
        intParam("levels", "にじみの段数", 1, 8, 5, "半径を半分ずつにしたにじみを重ねる数"),
        colorParam("color", "色", 0xFFFFFFFFu, "光に掛ける色"),
    };
    d.video = makeProcessor(&bloomEffect, &bloomIdentity);
    return d;
}

EffectDefinition defineChromaticAberration()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kChromaticAberration;
    d.info.name = "色収差";
    d.info.description = "赤と青をずらし、レンズの色のにじみを再現します。放射状は端ほど大きくずれます";
    d.info.category = model::EffectCategory::Staging;
    model::EffectParamInfo center = pointParam("center", "中心", -20000, 20000, 0, 0, "放射状のずれの中心（絵の中心から）");
    center.previewHandle = true;
    d.info.params = {
        choiceParam("mode", "ずれ方", {"放射状", "方向"}, 0),
        numberParam("amount", "ずれの量", -500, 500, 8, 0.5, 1, "px", "放射状では絵の角でのずれ。負で赤と青が入れ替わります"),
        numberParam("angle", "方向", -360, 360, 0, 1, 0, "°", "「方向」のときのずれる向き"),
        center,
        boolParam("expand", "外側にはみ出す", false,
                  "文字や図形の外側にも色のずれを描きます（絵が広がります）。オフでは大きさを保ちます"),
    };
    d.video = makeProcessor(&chromaticEffect, &chromaticIdentity);
    return d;
}

} // namespace destiny::render::builtin
