// コーナーピン, メッシュワープ, ベジェワープ, タービュレントディスプレイス.

#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "WarpCommon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace destiny::render::builtin {

namespace {

double scaleOf(double s)
{
    return s > 0 ? s : 1.0;
}

/// A point parameter that is an offset from a point of the effect's input
/// image (fx, fy: -0.5..0.5 of its size), with a preview handle there.
model::EffectParamInfo handlePoint(std::string key, std::string label, double fx, double fy)
{
    model::EffectParamInfo p = pointParam(std::move(key), std::move(label), -20000, 20000, 0, 0,
                                          "元の位置からのずれ（プレビューでドラッグできます）");
    p.previewHandle = true;
    p.handleOrigin = model::EffectParamInfo::HandleOrigin::EffectInput;
    p.handleFractionX = fx;
    p.handleFractionY = fy;
    return p;
}

Vec2 offsetOf(const model::Effect& e, const std::string& key, const EffectContext& ctx)
{
    return {e.value(key + ".x") * scaleOf(ctx.scaleX), e.value(key + ".y") * scaleOf(ctx.scaleY)};
}

bool allZero(const model::Effect& e, const std::vector<std::string>& keys)
{
    return std::all_of(keys.begin(), keys.end(), [&](const std::string& k) {
        return std::abs(e.value(k + ".x")) < 1e-9 && std::abs(e.value(k + ".y")) < 1e-9;
    });
}

// ---- コーナーピン ------------------------------------------------------------------------

const std::vector<std::string>& cornerKeys()
{
    static const std::vector<std::string> k = {"topLeft", "topRight", "bottomRight", "bottomLeft"};
    return k;
}

void cornerPinEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const int w = img.image.width;
    const int h = img.image.height;
    const std::array<Vec2, 4> base = {Vec2{0, 0}, Vec2{double(w), 0}, Vec2{double(w), double(h)}, Vec2{0, double(h)}};
    std::array<Vec2, 4> q{};
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
    for (std::size_t k = 0; k < 4; ++k) {
        const Vec2 o = offsetOf(e, cornerKeys()[k], ctx);
        q[k] = {base[k].x + o.x, base[k].y + o.y};
        minX = std::min(minX, q[k].x);
        minY = std::min(minY, q[k].y);
        maxX = std::max(maxX, q[k].x);
        maxY = std::max(maxY, q[k].y);
    }
    // Square (u, v in 0..1) -> quad, the projective map of Heckbert (1989).
    const double dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x, dx3 = q[0].x - q[1].x + q[2].x - q[3].x;
    const double dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y, dy3 = q[0].y - q[1].y + q[2].y - q[3].y;
    double g = 0, hh = 0;
    const double den = dx1 * dy2 - dx2 * dy1;
    if (std::abs(dx3) > 1e-9 || std::abs(dy3) > 1e-9) {
        if (std::abs(den) < 1e-12) {
            return; // degenerate (three corners on a line)
        }
        g = (dx3 * dy2 - dx2 * dy3) / den;
        hh = (dx1 * dy3 - dx3 * dy1) / den;
    }
    const double a = q[1].x - q[0].x + g * q[1].x, b = q[3].x - q[0].x + hh * q[3].x, c = q[0].x;
    const double d = q[1].y - q[0].y + g * q[1].y, ee = q[3].y - q[0].y + hh * q[3].y, f = q[0].y;
    // Inverse (adjugate of [[a b c][d e f][g h 1]]).
    const double A = ee - f * hh, B = c * hh - b, C = b * f - c * ee;
    const double D = f * g - d, E = a - c * g, F = c * d - a * f;
    const double G = d * hh - ee * g, H = b * g - a * hh, I = a * ee - b * d;
    if (std::abs(I) < 1e-12 && std::abs(G) < 1e-12 && std::abs(H) < 1e-12) {
        return;
    }
    // The side of the plane the picture is on (the centre of the quad).
    const double mcx = (q[0].x + q[1].x + q[2].x + q[3].x) / 4, mcy = (q[0].y + q[1].y + q[2].y + q[3].y) / 4;
    const double side = G * mcx + H * mcy + I;
    const double x0 = std::floor(minX) - 1, y0 = std::floor(minY) - 1;
    const double outW = std::ceil(maxX) + 1 - x0, outH = std::ceil(maxY) + 1 - y0;
    if (outW > kMaxSide || outH > kMaxSide || outW < 1 || outH < 1) {
        return;
    }
    const int W = static_cast<int>(outW), Hh = static_cast<int>(outH);
    const PremulImage in = PremulImage::from(img.image);
    PremulImage out;
    out.width = W;
    out.height = Hh;
    out.v.assign(sz(W) * sz(Hh) * 4, 0.0f);
    parallelFor(Hh, 8, [&](int r0, int r1) {
        for (int y = r0; y < r1; ++y) {
            const double Y = y + 0.5 + y0;
            for (int x = 0; x < W; ++x) {
                const double X = x + 0.5 + x0;
                const double wv = G * X + H * Y + I;
                if (wv * side <= 0) {
                    continue; // behind: the other half of the projective plane
                }
                const double u = (A * X + B * Y + C) / wv;
                const double v = (D * X + E * Y + F) / wv;
                if (u < -0.05 || u > 1.05 || v < -0.05 || v > 1.05) {
                    continue;
                }
                float s[4];
                in.sample(u * w, v * h, false, s);
                std::copy(s, s + 4, out.at(x, y));
            }
        }
    });
    img.image = out.toRgba();
    img.offsetX += x0 + W / 2.0 - w / 2.0;
    img.offsetY += y0 + Hh / 2.0 - h / 2.0;
}

bool cornerPinIdentity(const model::Effect& e)
{
    return allZero(e, cornerKeys());
}

// ---- メッシュワープ ----------------------------------------------------------------------

constexpr int kMesh = 4; // vertices per side (3 x 3 cells)

std::string meshKey(int row, int col)
{
    return "p" + std::to_string(row) + std::to_string(col);
}

const std::vector<std::string>& meshKeys()
{
    static const std::vector<std::string> k = [] {
        std::vector<std::string> v;
        for (int r = 0; r < kMesh; ++r) {
            for (int c = 0; c < kMesh; ++c) {
                v.push_back(meshKey(r, c));
            }
        }
        return v;
    }();
    return k;
}

/// Catmull-Rom through 4 values of a row (ends extended linearly).
double catmull(const std::array<double, kMesh>& p, double s)
{
    const double g = std::clamp(s, -0.2, 1.2) * (kMesh - 1);
    const int i = std::clamp(static_cast<int>(std::floor(g)), 0, kMesh - 2);
    const double t = g - i;
    auto at = [&](int k) {
        if (k < 0) {
            return 2 * p[0] - p[1];
        }
        if (k >= kMesh) {
            return 2 * p[kMesh - 1] - p[kMesh - 2];
        }
        return p[static_cast<std::size_t>(k)];
    };
    const double p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
    return 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t * t * t);
}

void meshWarpEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    std::array<std::array<double, kMesh>, kMesh> ox{}, oy{};
    for (int r = 0; r < kMesh; ++r) {
        for (int c = 0; c < kMesh; ++c) {
            const Vec2 o = offsetOf(e, meshKey(r, c), ctx);
            ox[sz(r)][sz(c)] = o.x;
            oy[sz(r)][sz(c)] = o.y;
        }
    }
    const double w = img.image.width, h = img.image.height;
    meshWarp(img, ctx.draft ? 24 : 48, [&](double u, double v) {
        std::array<double, kMesh> cx{}, cy{};
        for (std::size_t r = 0; r < kMesh; ++r) {
            cx[r] = catmull(ox[r], u);
            cy[r] = catmull(oy[r], u);
        }
        return Vec2{u * w + catmull(cx, v), v * h + catmull(cy, v)};
    });
}

bool meshWarpIdentity(const model::Effect& e)
{
    return allZero(e, meshKeys());
}

// ---- ベジェワープ ------------------------------------------------------------------------

struct BezierKey {
    const char* key;
    const char* label;
    double fx, fy; // where it starts on the picture
};

constexpr double kThird = 1.0 / 6.0; // 1/3 of the way along an edge, from the centre
const std::array<BezierKey, 12>& bezierKeys()
{
    static const std::array<BezierKey, 12> k = {{
        {"topLeft", "左上の頂点", -0.5, -0.5},
        {"topLeftTangent", "上辺の接線（左）", -kThird, -0.5},
        {"topRightTangent", "上辺の接線（右）", kThird, -0.5},
        {"topRight", "右上の頂点", 0.5, -0.5},
        {"rightTopTangent", "右辺の接線（上）", 0.5, -kThird},
        {"rightBottomTangent", "右辺の接線（下）", 0.5, kThird},
        {"bottomRight", "右下の頂点", 0.5, 0.5},
        {"bottomRightTangent", "下辺の接線（右）", kThird, 0.5},
        {"bottomLeftTangent", "下辺の接線（左）", -kThird, 0.5},
        {"bottomLeft", "左下の頂点", -0.5, 0.5},
        {"leftBottomTangent", "左辺の接線（下）", -0.5, kThird},
        {"leftTopTangent", "左辺の接線（上）", -0.5, -kThird},
    }};
    return k;
}

Vec2 cubic(Vec2 a, Vec2 b, Vec2 c, Vec2 d, double t)
{
    const double s = 1 - t;
    const double k0 = s * s * s, k1 = 3 * s * s * t, k2 = 3 * s * t * t, k3 = t * t * t;
    return {k0 * a.x + k1 * b.x + k2 * c.x + k3 * d.x, k0 * a.y + k1 * b.y + k2 * c.y + k3 * d.y};
}

void bezierWarpEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double w = img.image.width, h = img.image.height;
    std::array<Vec2, 12> p{};
    for (std::size_t i = 0; i < 12; ++i) {
        const BezierKey& k = bezierKeys()[i];
        const Vec2 o = offsetOf(e, k.key, ctx);
        p[i] = {(k.fx + 0.5) * w + o.x, (k.fy + 0.5) * h + o.y};
    }
    const Vec2 tl = p[0], tr = p[3], br = p[6], bl = p[9];
    // A Coons patch bounded by the four cubic edges.
    meshWarp(img, ctx.draft ? 24 : 48, [&](double u, double v) {
        const Vec2 top = cubic(tl, p[1], p[2], tr, u);
        const Vec2 bottom = cubic(bl, p[8], p[7], br, u);
        const Vec2 left = cubic(tl, p[11], p[10], bl, v);
        const Vec2 right = cubic(tr, p[4], p[5], br, v);
        const double s = 1 - u, t = 1 - v;
        return Vec2{t * top.x + v * bottom.x + s * left.x + u * right.x -
                        (s * t * tl.x + u * t * tr.x + s * v * bl.x + u * v * br.x),
                    t * top.y + v * bottom.y + s * left.y + u * right.y -
                        (s * t * tl.y + u * t * tr.y + s * v * bl.y + u * v * br.y)};
    });
}

bool bezierWarpIdentity(const model::Effect& e)
{
    std::vector<std::string> keys;
    for (const BezierKey& k : bezierKeys()) {
        keys.emplace_back(k.key);
    }
    return allZero(e, keys);
}

// ---- タービュレントディスプレイス ------------------------------------------------------------

void turbulentEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double sx = scaleOf(ctx.scaleX), sy = scaleOf(ctx.scaleY);
    const int type = static_cast<int>(e.value("type", 0));
    const double amount = e.value("amount", 50);
    const double size = std::max(1.0, e.value("size", 100));
    const double offX = e.value("offset.x"), offY = e.value("offset.y");
    const double octaves = std::clamp(e.value("complexity", 1), 1.0, 10.0);
    const double z = (e.value("evolution", 0) + e.value("evolutionSpeed", 0) * ctx.localSeconds) / 360.0;
    const int pin = static_cast<int>(e.value("pin", 1)); // なし / すべての辺 / 左右 / 上下
    const std::uint64_t seed = ctx.seed ^ (static_cast<std::uint64_t>(e.value("seed", 0)) * 0x9E3779B97F4A7C15ull);
    const bool pinX = pin == 1 || pin == 2;
    const bool pinY = pin == 1 || pin == 3;
    const int padX = pinX ? 0 : static_cast<int>(std::ceil(std::abs(amount) * sx));
    const int padY = pinY ? 0 : static_cast<int>(std::ceil(std::abs(amount) * sy));
    const int w0 = img.image.width, h0 = img.image.height;
    const PremulImage src = PremulImage::from(img.image, padX, padY);
    PremulImage out = src;
    const double cx = src.width / 2.0, cy = src.height / 2.0;
    const double bandX = std::max(1.0, std::min(size * sx, w0 / 2.0));
    const double bandY = std::max(1.0, std::min(size * sy, h0 / 2.0));
    auto field = [&](double qx, double qy) -> Vec2 {
        auto n = [&](double x, double y, std::uint64_t s, double gain) { return fbm3(x, y, z, octaves, 2.0, gain, seed + s); };
        switch (type) {
        case 1: // 乱気流（なめらか）
            return {n(qx, qy, 1, 0.4), n(qx, qy, 2, 0.4)};
        case 2:   // 膨張
        case 3: { // ねじれ
            constexpr double kE = 0.05;
            const double gx = (n(qx + kE, qy, 5, 0.5) - n(qx - kE, qy, 5, 0.5)) / (2 * kE);
            const double gy = (n(qx, qy + kE, 5, 0.5) - n(qx, qy - kE, 5, 0.5)) / (2 * kE);
            return type == 2 ? Vec2{-gx * 0.3, -gy * 0.3} : Vec2{gy * 0.3, -gx * 0.3};
        }
        case 4: return {n(qx, qy, 1, 0.5), 0}; // 横方向
        case 5: return {0, n(qx, qy, 2, 0.5)}; // 縦方向
        default: { // 乱気流：もう一度ずらしてから読む（渦を巻く流れ）
            const double wx = qx + 0.6 * n(qx, qy, 11, 0.5), wy = qy + 0.6 * n(qx, qy, 12, 0.5);
            return {n(wx, wy, 1, 0.5), n(wx, wy, 2, 0.5)};
        }
        }
    };
    parallelFor(src.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < src.width; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                // Pinned edges: the push fades to nothing at the picture's edge.
                double k = 1.0;
                if (pinX) {
                    const double d = std::min(px - padX, padX + w0 - px);
                    const double t = std::clamp(d / bandX, 0.0, 1.0);
                    k *= t * t * (3 - 2 * t);
                }
                if (pinY) {
                    const double d = std::min(py - padY, padY + h0 - py);
                    const double t = std::clamp(d / bandY, 0.0, 1.0);
                    k *= t * t * (3 - 2 * t);
                }
                float* o = out.at(x, y);
                if (k <= 0) {
                    const float* s = src.at(x, y);
                    std::copy(s, s + 4, o);
                    continue;
                }
                const double qx = ((px - cx) / sx - offX) / size, qy = ((py - cy) / sy - offY) / size;
                const Vec2 d = field(qx, qy);
                float s[4];
                src.sample(px + d.x * amount * sx * k, py + d.y * amount * sy * k, false, s);
                std::copy(s, s + 4, o);
            }
        }
    });
    img.image = out.toRgba();
}

bool turbulentIdentity(const model::Effect& e)
{
    return std::abs(e.value("amount", 50)) < 1e-9;
}

} // namespace

EffectDefinition defineCornerPin()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kCornerPin;
    d.info.name = "コーナーピン";
    d.info.description = "四隅を好きな位置に動かし、遠近のある形に変形します（看板や画面へのはめ込みに）。"
                         "四隅はプレビューでドラッグできます";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        handlePoint("topLeft", "左上", -0.5, -0.5),
        handlePoint("topRight", "右上", 0.5, -0.5),
        handlePoint("bottomRight", "右下", 0.5, 0.5),
        handlePoint("bottomLeft", "左下", -0.5, 0.5),
    };
    d.video = makeProcessor(&cornerPinEffect, &cornerPinIdentity);
    return d;
}

EffectDefinition defineMeshWarp()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kMeshWarp;
    d.info.name = "メッシュワープ";
    d.info.description = "絵の上の 4×4 の格子の点を動かして、なめらかにゆがめます。点はプレビューでドラッグできます";
    d.info.category = model::EffectCategory::Transform;
    for (int r = 0; r < kMesh; ++r) {
        for (int c = 0; c < kMesh; ++c) {
            d.info.params.push_back(handlePoint(meshKey(r, c),
                                                "格子 " + std::to_string(r + 1) + "行" + std::to_string(c + 1) + "列",
                                                -0.5 + c / double(kMesh - 1), -0.5 + r / double(kMesh - 1)));
        }
    }
    d.video = makeProcessor(&meshWarpEffect, &meshWarpIdentity);
    return d;
}

EffectDefinition defineBezierWarp()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kBezierWarp;
    d.info.name = "ベジェワープ";
    d.info.description = "四辺をベジェ曲線（4 つの頂点と 8 つの接線）にして曲げます。旗のはためき・ページのめくれ・膨らみに。"
                         "点はプレビューでドラッグできます";
    d.info.category = model::EffectCategory::Transform;
    for (const BezierKey& k : bezierKeys()) {
        d.info.params.push_back(handlePoint(k.key, k.label, k.fx, k.fy));
    }
    d.video = makeProcessor(&bezierWarpEffect, &bezierWarpIdentity);
    return d;
}

EffectDefinition defineTurbulentDisplace()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kTurbulentDisplace;
    d.info.name = "タービュレントディスプレイス";
    d.info.description = "フラクタルノイズで絵を乱流のようにゆがめます。煙・炎・水中・揺らめき・旗に。展開を動かすと流れます";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        choiceParam("type", "変形の種類", {"乱気流", "乱気流（なめらか）", "膨張", "ねじれ", "横方向", "縦方向"}, 0),
        numberParam("amount", "量", -2000, 2000, 50, 1, 0, "px", "画素がずれる最大の距離"),
        numberParam("size", "サイズ", 2, 5000, 100, 1, 0, "px", "うねりの大きさ"),
        pointParam("offset", "乱気流のオフセット", -100000, 100000, 0, 0, "模様の位置をずらします"),
        numberParam("complexity", "複雑度", 1, 10, 1, 0.1, 1, {}, "細かいうねりを重ねる段数"),
        numberParam("evolution", "展開", -36000, 36000, 0, 1, 0, "°", "模様の形の変化（キーフレームで動かします）"),
        numberParam("evolutionSpeed", "展開の速さ", -3600, 3600, 0, 1, 0, "°/秒", "時間とともに自動で展開します"),
        choiceParam("pin", "固定", {"なし", "すべての辺", "左右の辺", "上下の辺"}, 1,
                    "固定した辺は動かず、そこへ向かってゆがみが弱まります（なしでは絵の外へもはみ出します）"),
        intParam("seed", "乱数シード", 0, 99999, 0),
    };
    d.video = makeProcessor(&turbulentEffect, &turbulentIdentity);
    return d;
}

} // namespace destiny::render::builtin
