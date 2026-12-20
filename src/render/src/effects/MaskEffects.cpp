// マスク (shape masks) and ディスプレイスメントマップ.

#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace destiny::render::builtin {

namespace {

// ---- マスク ----------------------------------------------------------------------------

struct V2 {
    double x, y;
};

/// Signed distance to a closed polygon (negative inside).
double polygonDistance(const std::vector<V2>& v, V2 p)
{
    double d = 1e300;
    bool inside = false;
    for (std::size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
        const V2 e{v[j].x - v[i].x, v[j].y - v[i].y};
        const V2 w{p.x - v[i].x, p.y - v[i].y};
        const double t = std::clamp((w.x * e.x + w.y * e.y) / std::max(1e-12, e.x * e.x + e.y * e.y), 0.0, 1.0);
        const double bx = w.x - e.x * t, by = w.y - e.y * t;
        d = std::min(d, bx * bx + by * by);
        if (((v[i].y > p.y) != (v[j].y > p.y)) && (p.x < (v[j].x - v[i].x) * (p.y - v[i].y) / (v[j].y - v[i].y) + v[i].x)) {
            inside = !inside;
        }
    }
    return (inside ? -1.0 : 1.0) * std::sqrt(d);
}

std::vector<V2> regular(int n, double hw, double hh, double innerRatio = 0.0)
{
    std::vector<V2> v;
    const int points = innerRatio > 0 ? n * 2 : n;
    for (int k = 0; k < points; ++k) {
        const double a = -kPi / 2 + k * 2 * kPi / points;
        const double r = innerRatio > 0 && k % 2 == 1 ? innerRatio : 1.0;
        v.push_back({std::cos(a) * r * hw, std::sin(a) * r * hh});
    }
    return v;
}

void maskEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const int shape = static_cast<int>(e.value("shape", 0));
    const double sx = ctx.scaleX > 0 ? ctx.scaleX : 1.0;
    const double sy = ctx.scaleY > 0 ? ctx.scaleY : 1.0;
    const double hw = std::max(0.5, e.value("width", 200) * sx / 2);
    const double hh = std::max(0.5, e.value("height", 200) * sy / 2);
    const double cx = img.image.width / 2.0 + e.value("center.x") * sx;
    const double cy = img.image.height / 2.0 + e.value("center.y") * sy;
    const double rad = e.value("rotation", 0) * kPi / 180.0;
    const double cs = std::cos(rad), sn = std::sin(rad);
    const double feather = std::max(0.0, e.value("feather", 0) * std::min(sx, sy));
    const double round = std::clamp(e.value("roundness", 20) / 100.0, 0.0, 1.0) * std::min(hw, hh);
    const bool invert = e.value("invert", 0) >= 0.5;
    std::vector<V2> poly;
    switch (shape) {
    case 2: poly = regular(3, hw, hh); break;
    case 3: poly = regular(5, hw, hh); break;
    case 4: poly = regular(6, hw, hh); break;
    case 5: poly = regular(5, hw, hh, 0.45); break;
    default: break;
    }
    auto distance = [&](double x, double y) {
        // Into the shape's own axes (rotation clockwise on screen).
        const double dx = x - cx, dy = y - cy;
        const V2 p{dx * cs + dy * sn, -dx * sn + dy * cs};
        switch (shape) {
        case 0:   // 四角形
        case 6: { // 角丸四角形
            const double r = shape == 6 ? round : 0.0;
            const double qx = std::abs(p.x) - (hw - r), qy = std::abs(p.y) - (hh - r);
            return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
        }
        case 1: { // 円（楕円）: scaled distance, good near the edge
            const double k = std::hypot(p.x / hw, p.y / hh);
            return (k - 1.0) * std::min(hw, hh);
        }
        default: return polygonDistance(poly, p);
        }
    };
    const int w = img.image.width;
    parallelFor(img.image.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                std::uint8_t* px = img.image.pixel(x, y);
                if (px[3] == 0) {
                    continue;
                }
                const double d = distance(x + 0.5, y + 0.5);
                // Inside: 1; the edge is antialiased over a pixel, or feathered.
                double a = feather > 0.5 ? std::clamp(0.5 - d / feather, 0.0, 1.0) : std::clamp(0.5 - d, 0.0, 1.0);
                if (feather > 0.5) {
                    a = a * a * (3 - 2 * a);
                }
                if (invert) {
                    a = 1.0 - a;
                }
                px[3] = to8(px[3] * a);
            }
        }
    });
}

bool maskIdentity(const model::Effect&)
{
    return false;
}

// ---- ディスプレイスメントマップ ---------------------------------------------------------------

double hashNoise(std::uint64_t seed, std::int64_t x, std::int64_t y)
{
    std::uint64_t h = seed ^ (static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15ull) ^
                      (static_cast<std::uint64_t>(y) * 0xC2B2AE3D27D4EB4Full);
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return static_cast<double>(h >> 11) / 9007199254740992.0;
}

/// Smooth value noise in -1..1, 2 octaves.
double noise2(double x, double y, std::uint64_t seed)
{
    double sum = 0, amp = 1, norm = 0;
    for (int o = 0; o < 2; ++o) {
        const double fx = std::floor(x), fy = std::floor(y);
        const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy);
        const double u = (x - fx) * (x - fx) * (3 - 2 * (x - fx));
        const double v = (y - fy) * (y - fy) * (3 - 2 * (y - fy));
        const double a = hashNoise(seed, ix, iy), b = hashNoise(seed, ix + 1, iy);
        const double c = hashNoise(seed, ix, iy + 1), d = hashNoise(seed, ix + 1, iy + 1);
        sum += amp * ((a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v);
        norm += amp;
        amp *= 0.5;
        x *= 2;
        y *= 2;
        seed += 0x51ED27;
    }
    return sum / norm * 2.0 - 1.0;
}

void displacementEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const int map = static_cast<int>(e.value("map", 0));
    const double sx = ctx.scaleX > 0 ? ctx.scaleX : 1.0;
    const double sy = ctx.scaleY > 0 ? ctx.scaleY : 1.0;
    const double ax = e.value("amountX", 30) * sx;
    const double ay = e.value("amountY", 30) * sy;
    const double size = std::max(1.0, e.value("size", 120) * std::min(sx, sy));
    const double t = e.value("speed", 50) / 100.0 * ctx.localSeconds;
    const std::uint64_t seed = ctx.seed ^ (static_cast<std::uint64_t>(e.value("seed", 0)) * 0x2545F4914F6CDD1Dull);
    const int padX = static_cast<int>(std::ceil(std::abs(ax)));
    const int padY = static_cast<int>(std::ceil(std::abs(ay)));
    const PremulImage src = PremulImage::from(img.image, padX, padY);
    const RgbaImage self = map == 5 ? padImage(img.image, padX, padY) : RgbaImage();
    PremulImage out = src;
    const double cx = src.width / 2.0, cy = src.height / 2.0;
    parallelFor(src.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < src.width; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                double mx = 0, my = 0; // -1..1
                switch (map) {
                case 0: // ノイズ
                    mx = noise2(px / size + t, py / size, seed);
                    my = noise2(px / size, py / size - t, seed + 7777);
                    break;
                case 1: mx = std::sin(2 * kPi * (py / size + t)); break; // 横波（行が横へずれる）
                case 2: my = std::sin(2 * kPi * (px / size + t)); break; // 縦波
                case 3: { // 同心円の波
                    const double dx = px - cx, dy = py - cy, r = std::hypot(dx, dy);
                    const double s = std::sin(2 * kPi * (r / size - t));
                    if (r > 1e-6) {
                        mx = dx / r * s;
                        my = dy / r * s;
                    }
                    break;
                }
                case 4: { // 渦巻き：中心ほど強く回る
                    const double dx = px - cx, dy = py - cy, r = std::hypot(dx, dy);
                    const double fall = std::max(0.0, 1.0 - r / (size * 3));
                    if (r > 1e-6) {
                        mx = -dy / r * fall;
                        my = dx / r * fall;
                    }
                    break;
                }
                default: { // このオブジェクトの明るさ
                    const std::uint8_t* q = self.pixel(x, y);
                    const double v = q[3] > 0 ? luma709(q[0], q[1], q[2]) / 255.0 * 2.0 - 1.0 : 0.0;
                    mx = my = v;
                    break;
                }
                }
                float s[4];
                src.sample(px + mx * ax, py + my * ay, false, s);
                float* o = out.at(x, y);
                o[0] = s[0];
                o[1] = s[1];
                o[2] = s[2];
                o[3] = s[3];
            }
        }
    });
    img.image = out.toRgba();
}

bool displacementIdentity(const model::Effect& e)
{
    return std::abs(e.value("amountX", 30)) < 1e-9 && std::abs(e.value("amountY", 30)) < 1e-9;
}

} // namespace

EffectDefinition defineMask()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kMask;
    d.info.name = "マスク";
    d.info.description = "図形の形にオブジェクトを切り抜きます（反転で図形の部分を消す）。中心はプレビューでもドラッグできます";
    d.info.category = model::EffectCategory::Transform;
    model::EffectParamInfo center = pointParam("center", "中心", -8000, 8000, 0, 0, "オブジェクトの絵の中心からの位置");
    center.previewHandle = true;
    d.info.params = {
        choiceParam("shape", "形", {"四角形", "円", "三角形", "五角形", "六角形", "星形", "角丸四角形"}, 1),
        center,
        numberParam("width", "幅", 0, 20000, 400, 1, 0, "px", {}, model::ParamUi::SpinBox),
        numberParam("height", "高さ", 0, 20000, 400, 1, 0, "px", {}, model::ParamUi::SpinBox),
        numberParam("rotation", "回転", -3600, 3600, 0, 1, 1, "°", {}, model::ParamUi::SpinBox),
        numberParam("roundness", "角の丸み", 0, 100, 20, 1, 0, "%", "角丸四角形の角"),
        numberParam("feather", "ぼかし", 0, 2000, 0, 1, 0, "px", "境界をぼかす幅"),
        boolParam("invert", "マスクの反転", false, "図形の内側を消し、外側を残します"),
    };
    d.video = makeProcessor(&maskEffect, &maskIdentity);
    return d;
}

EffectDefinition defineDisplacementMap()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kDisplacement;
    d.info.name = "ディスプレイスメントマップ";
    d.info.description = "模様（マップ）の値に従って画素をずらし、ゆがませます。揺らぎ・水面・熱気・渦などに";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        choiceParam("map", "マップ", {"ノイズ", "横波", "縦波", "同心円の波", "渦巻き", "このオブジェクトの明るさ"}, 0),
        numberParam("amountX", "横のずれ", -2000, 2000, 30, 1, 0, "px", "マップの値が最大のときのずれ（負で逆向き）"),
        numberParam("amountY", "縦のずれ", -2000, 2000, 30, 1, 0, "px"),
        numberParam("size", "模様の大きさ", 1, 5000, 120, 1, 0, "px"),
        numberParam("speed", "動く速さ", -1000, 1000, 50, 1, 0, "%", "模様が時間とともに流れる速さ（0 で止まる）"),
        intParam("seed", "乱数シード", 0, 99999, 0),
    };
    d.video = makeProcessor(&displacementEffect, &displacementIdentity);
    return d;
}

} // namespace destiny::render::builtin
