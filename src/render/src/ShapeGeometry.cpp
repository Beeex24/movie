#include "destiny/render/ShapeGeometry.h"

#include "effects/BuiltinEffects.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace destiny::render {

using builtin::kPi;

namespace {

constexpr int kMaxVertices = 8;

enum Kind { Rect = 0, Ellipse = 1, Polygon = 2, Star = 3, Path = 4 };

std::string vertexKey(int i)
{
    return "p" + std::to_string(i);
}

void arc(ShapePath& out, double cx, double cy, double r, double from, double to, int steps)
{
    for (int k = 0; k <= steps; ++k) {
        const double a = from + (to - from) * k / steps;
        out.points.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
    }
}

} // namespace

model::EffectInfo shapeObjectInfo()
{
    using namespace builtin;
    model::EffectInfo info;
    info.type = model::effect_type::kShape;
    info.name = "シェイプ";
    info.description = "長方形・楕円・多角形・星形・自由なパスを、塗りと線で描きます。パスのトリミングとリピーターつき";
    info.category = model::EffectCategory::Other;
    info.target = model::EffectTarget::Generator;
    auto shapeIs = [](double lo, double hi) { return model::EffectParamInfo::HandleCondition{"shape", lo, hi}; };
    info.params = {
        choiceParam("shape", "形", {"長方形", "楕円", "多角形", "星形", "パス"}, 0),
        numberParam("width", "幅", 0, 20000, 400, 1, 0, "px", "長方形・楕円", model::ParamUi::SpinBox),
        numberParam("height", "高さ", 0, 20000, 300, 1, 0, "px", "長方形・楕円", model::ParamUi::SpinBox),
        numberParam("roundness", "角の丸み", 0, 10000, 0, 1, 0, "px", "長方形の角の半径"),
        numberParam("radius", "半径", 0, 20000, 200, 1, 0, "px", "多角形・星形", model::ParamUi::SpinBox),
        intParam("sides", "頂点の数", 3, 64, 5, "多角形の辺・星形の角の数"),
        numberParam("innerRadius", "内側の半径", 1, 100, 45, 1, 0, "%", "星形のへこみ"),
        intParam("vertices", "パスの点の数", 2, kMaxVertices, 4),
    };
    const std::array<std::array<double, 2>, kMaxVertices> defaults = {{
        {-300, 80}, {-100, -120}, {100, 120}, {300, -80}, {300, 150}, {100, 250}, {-100, 250}, {-300, 150}}};
    for (int i = 1; i <= kMaxVertices; ++i) {
        model::EffectParamInfo p = pointParam(vertexKey(i), "パスの点 " + std::to_string(i), -20000, 20000,
                                              defaults[static_cast<std::size_t>(i - 1)][0],
                                              defaults[static_cast<std::size_t>(i - 1)][1],
                                              "オブジェクトの位置から。プレビューでドラッグできます");
        p.previewHandle = true;
        p.handleOrigin = model::EffectParamInfo::HandleOrigin::ImageCenter;
        p.handleWhen = {shapeIs(4, 4), {"vertices", static_cast<double>(i), 1e300}};
        info.params.push_back(std::move(p));
    }
    const std::vector<model::EffectParamInfo> rest = {
        boolParam("closed", "パスを閉じる", false, "最後の点と最初の点をつなぎます"),
        boolParam("smooth", "なめらかなパス", true, "点を通る曲線にします（オフで折れ線）"),
        boolParam("fill", "塗り", true),
        colorParam("fillColor", "塗りの色", 0x3A8EE6FFu),
        boolParam("stroke", "線", false),
        colorParam("strokeColor", "線の色", 0xFFFFFFFFu),
        numberParam("strokeWidth", "線の幅", 0, 2000, 12, 0.5, 1, "px"),
        choiceParam("join", "角の形", {"マイター", "ラウンド", "ベベル"}, 1),
        choiceParam("cap", "線端", {"なし", "丸", "四角"}, 1),
        numberParam("dash", "破線の長さ", 0, 5000, 0, 1, 0, "px", "0 で実線"),
        numberParam("gap", "破線の間隔", 0, 5000, 20, 1, 0, "px"),
        numberParam("trimStart", "トリミング 開始", 0, 100, 0, 0.5, 1, "%", "パスのトリミング：描く範囲の始まり"),
        numberParam("trimEnd", "トリミング 終了", 0, 100, 100, 0.5, 1, "%", "パスのトリミング：描く範囲の終わり"),
        numberParam("trimOffset", "トリミング オフセット", -36000, 36000, 0, 1, 0, "°", "範囲をパスに沿って回します（360° で 1 周）"),
        intParam("copies", "リピーター コピー数", 1, 500, 1, "1 で繰り返しなし"),
        numberParam("repeatX", "リピーター 位置 X", -20000, 20000, 120, 1, 0, "px", "コピーごとにずれる量"),
        numberParam("repeatY", "リピーター 位置 Y", -20000, 20000, 0, 1, 0, "px"),
        numberParam("repeatRotation", "リピーター 回転", -3600, 3600, 0, 1, 1, "°", "コピーごとに回る角度"),
        numberParam("repeatScale", "リピーター 拡大率", 1, 1000, 100, 1, 0, "%", "コピーごとに掛かる拡大率"),
        numberParam("repeatOpacityStart", "リピーター 開始の不透明度", 0, 100, 100, 1, 0, "%"),
        numberParam("repeatOpacityEnd", "リピーター 終了の不透明度", 0, 100, 100, 1, 0, "%"),
    };
    info.params.insert(info.params.end(), rest.begin(), rest.end());
    return info;
}

ShapePath shapeOutline(const model::Effect& v)
{
    ShapePath out;
    const int kind = static_cast<int>(v.value("shape", 0));
    switch (kind) {
    case Rect: {
        const double hw = std::max(0.0, v.value("width", 400)) / 2, hh = std::max(0.0, v.value("height", 300)) / 2;
        const double r = std::clamp(v.value("roundness", 0), 0.0, std::min(hw, hh));
        out.closed = true;
        out.points.push_back({0, -hh}); // top centre, clockwise
        if (r > 0) {
            const int steps = std::clamp(static_cast<int>(r / 3), 4, 32);
            arc(out, hw - r, -hh + r, r, -kPi / 2, 0, steps);
            arc(out, hw - r, hh - r, r, 0, kPi / 2, steps);
            arc(out, -hw + r, hh - r, r, kPi / 2, kPi, steps);
            arc(out, -hw + r, -hh + r, r, kPi, 1.5 * kPi, steps);
        } else {
            out.points.push_back({hw, -hh});
            out.points.push_back({hw, hh});
            out.points.push_back({-hw, hh});
            out.points.push_back({-hw, -hh});
        }
        break;
    }
    case Ellipse: {
        const double rx = std::max(0.0, v.value("width", 400)) / 2, ry = std::max(0.0, v.value("height", 300)) / 2;
        out.closed = true;
        const int steps = std::clamp(static_cast<int>(std::max(rx, ry) / 2), 32, 360);
        for (int k = 0; k < steps; ++k) {
            const double a = -kPi / 2 + 2 * kPi * k / steps;
            out.points.push_back({rx * std::cos(a), ry * std::sin(a)});
        }
        break;
    }
    case Polygon:
    case Star: {
        const double r = std::max(0.0, v.value("radius", 200));
        const int n = std::clamp(static_cast<int>(v.value("sides", 5)), 3, 64);
        const double inner = std::clamp(v.value("innerRadius", 45) / 100.0, 0.01, 1.0) * r;
        out.closed = true;
        const int count = kind == Star ? 2 * n : n;
        for (int k = 0; k < count; ++k) {
            const double a = -kPi / 2 + 2 * kPi * k / count;
            const double rr = kind == Star && k % 2 == 1 ? inner : r;
            out.points.push_back({rr * std::cos(a), rr * std::sin(a)});
        }
        break;
    }
    default: { // パス
        const int n = std::clamp(static_cast<int>(v.value("vertices", 4)), 2, kMaxVertices);
        std::vector<std::array<double, 2>> p;
        for (int i = 1; i <= n; ++i) {
            p.push_back({v.value(vertexKey(i) + ".x"), v.value(vertexKey(i) + ".y")});
        }
        out.closed = v.value("closed", 0) >= 0.5 && n >= 3;
        if (v.value("smooth", 1) < 0.5) {
            out.points = p;
            break;
        }
        // Centripetal Catmull-Rom through the points (no loops or cusps).
        const int segs = out.closed ? n : n - 1;
        auto at = [&](int i) {
            if (out.closed) {
                return p[static_cast<std::size_t>((i % n + n) % n)];
            }
            if (i < 0) {
                return std::array<double, 2>{2 * p[0][0] - p[1][0], 2 * p[0][1] - p[1][1]};
            }
            if (i >= n) {
                const auto& a = p[static_cast<std::size_t>(n - 1)];
                const auto& b = p[static_cast<std::size_t>(n - 2)];
                return std::array<double, 2>{2 * a[0] - b[0], 2 * a[1] - b[1]};
            }
            return p[static_cast<std::size_t>(i)];
        };
        constexpr int kSteps = 24;
        for (int s = 0; s < segs; ++s) {
            const auto p0 = at(s - 1), p1 = at(s), p2 = at(s + 1), p3 = at(s + 2);
            auto knot = [](const std::array<double, 2>& a, const std::array<double, 2>& b) {
                return std::max(1e-6, std::sqrt(std::hypot(b[0] - a[0], b[1] - a[1])));
            };
            const double t0 = 0, t1 = t0 + knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
            for (int k = 0; k < kSteps; ++k) {
                const double t = t1 + (t2 - t1) * k / kSteps;
                std::array<double, 2> r{};
                for (std::size_t c = 0; c < 2; ++c) {
                    const double a1 = (t1 - t) / (t1 - t0) * p0[c] + (t - t0) / (t1 - t0) * p1[c];
                    const double a2 = (t2 - t) / (t2 - t1) * p1[c] + (t - t1) / (t2 - t1) * p2[c];
                    const double a3 = (t3 - t) / (t3 - t2) * p2[c] + (t - t2) / (t3 - t2) * p3[c];
                    const double b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2;
                    const double b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3;
                    r[c] = (t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2;
                }
                out.points.push_back(r);
            }
        }
        if (!out.closed) {
            out.points.push_back(p.back());
        }
        break;
    }
    }
    return out;
}

double pathLength(const ShapePath& path)
{
    double len = 0;
    const std::size_t n = path.points.size();
    for (std::size_t i = 1; i < n; ++i) {
        len += std::hypot(path.points[i][0] - path.points[i - 1][0], path.points[i][1] - path.points[i - 1][1]);
    }
    if (path.closed && n > 1) {
        len += std::hypot(path.points[0][0] - path.points[n - 1][0], path.points[0][1] - path.points[n - 1][1]);
    }
    return len;
}

namespace {

/// Points of the path as an open list (closed paths repeat the first point at the end).
std::vector<std::array<double, 2>> unrolled(const ShapePath& path)
{
    std::vector<std::array<double, 2>> p = path.points;
    if (path.closed && !p.empty()) {
        p.push_back(p.front());
    }
    return p;
}

/// The open polyline from distance a to b (0 <= a <= b <= length).
std::vector<std::array<double, 2>> section(const std::vector<std::array<double, 2>>& p, double a, double b)
{
    std::vector<std::array<double, 2>> out;
    double at = 0;
    for (std::size_t i = 1; i < p.size(); ++i) {
        const double seg = std::hypot(p[i][0] - p[i - 1][0], p[i][1] - p[i - 1][1]);
        const double s0 = at, s1 = at + seg;
        auto lerp = [&](double d) {
            const double t = seg > 0 ? (d - s0) / seg : 0;
            return std::array<double, 2>{p[i - 1][0] + (p[i][0] - p[i - 1][0]) * t,
                                         p[i - 1][1] + (p[i][1] - p[i - 1][1]) * t};
        };
        if (s1 >= a && s0 <= b) {
            if (out.empty()) {
                out.push_back(lerp(std::max(a, s0)));
            }
            out.push_back(lerp(std::min(b, s1)));
        }
        at = s1;
        if (at > b) {
            break;
        }
    }
    return out;
}

} // namespace

std::vector<ShapePath> trimShape(const ShapePath& path, double startPercent, double endPercent, double offsetDegrees)
{
    const double len = pathLength(path);
    double s = std::clamp(startPercent, 0.0, 100.0) / 100.0;
    double e = std::clamp(endPercent, 0.0, 100.0) / 100.0;
    if (s > e) {
        std::swap(s, e);
    }
    if (len <= 0 || path.points.size() < 2) {
        return {};
    }
    if (e - s >= 1.0 - 1e-9) {
        return {path}; // all of it (closed stays closed)
    }
    if (e - s <= 1e-9) {
        return {};
    }
    const double shift = offsetDegrees / 360.0;
    double a = s + shift;
    a -= std::floor(a);
    double b = a + (e - s);
    const auto p = unrolled(path);
    std::vector<ShapePath> out;
    auto add = [&](double x, double y) {
        ShapePath piece;
        piece.points = section(p, x * len, y * len);
        if (piece.points.size() >= 2) {
            out.push_back(std::move(piece));
        }
    };
    if (b <= 1.0) {
        add(a, b);
    } else if (path.closed) {
        // Across the start point: one continuous piece.
        ShapePath piece;
        piece.points = section(p, a * len, len);
        const auto rest = section(p, 0, (b - 1.0) * len);
        piece.points.insert(piece.points.end(), rest.begin() + (rest.empty() ? 0 : 1), rest.end());
        if (piece.points.size() >= 2) {
            out.push_back(std::move(piece));
        }
    } else {
        add(a, 1.0); // open paths: the part past the end comes back at the start
        add(0.0, b - 1.0);
    }
    return out;
}

PathPoint pointAlong(const ShapePath& path, double fraction)
{
    PathPoint out;
    const auto p = unrolled(path);
    if (p.empty()) {
        return out;
    }
    if (p.size() == 1) {
        out.x = p[0][0];
        out.y = p[0][1];
        return out;
    }
    const double len = pathLength(path);
    double f = fraction;
    if (path.closed) {
        f -= std::floor(f);
    } else {
        f = std::clamp(f, 0.0, 1.0);
    }
    const double d = f * len;
    double at = 0;
    for (std::size_t i = 1; i < p.size(); ++i) {
        const double seg = std::hypot(p[i][0] - p[i - 1][0], p[i][1] - p[i - 1][1]);
        if (seg <= 0) {
            continue;
        }
        if (at + seg >= d || i + 1 == p.size()) {
            const double t = std::clamp((d - at) / seg, 0.0, 1.0);
            out.x = p[i - 1][0] + (p[i][0] - p[i - 1][0]) * t;
            out.y = p[i - 1][1] + (p[i][1] - p[i - 1][1]) * t;
            out.angle = std::atan2(p[i][1] - p[i - 1][1], p[i][0] - p[i - 1][0]) * 180.0 / kPi;
            return out;
        }
        at += seg;
    }
    out.x = p.back()[0];
    out.y = p.back()[1];
    return out;
}

std::array<double, 6> repeaterMatrix(const model::Effect& v, int index)
{
    // Each copy applies the step (scale, rotate, then move) once more.
    const double s = std::max(0.0001, v.value("repeatScale", 100) / 100.0);
    const double r = v.value("repeatRotation", 0) * kPi / 180.0;
    const double tx = v.value("repeatX", 120), ty = v.value("repeatY", 0);
    std::array<double, 6> m{1, 0, 0, 1, 0, 0};
    const double a = s * std::cos(r), b = s * std::sin(r), c = -s * std::sin(r), d = s * std::cos(r);
    for (int i = 0; i < index; ++i) {
        // m = step * m
        const std::array<double, 6> n{a * m[0] + c * m[1], b * m[0] + d * m[1], a * m[2] + c * m[3],
                                      b * m[2] + d * m[3], a * m[4] + c * m[5] + tx, b * m[4] + d * m[5] + ty};
        m = n;
    }
    return m;
}

double repeaterOpacity(const model::Effect& v, int index, int copies)
{
    const double a = v.value("repeatOpacityStart", 100) / 100.0, b = v.value("repeatOpacityEnd", 100) / 100.0;
    const double t = copies > 1 ? static_cast<double>(index) / (copies - 1) : 0.0;
    return std::clamp(a + (b - a) * t, 0.0, 1.0);
}

} // namespace destiny::render
