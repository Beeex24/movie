// The built-in custom objects (AviUtl's list): 集中線, 走直線, カウンター,
// レンズフレア, 雲, 星, 雪, 雨, ランダム小物配置(カメラ制御), ライン(移動軌跡),
// 扇型, 多角形, 周辺ボケ光量, フレア, 水面. Destiny's own definitions: see
// docs/CUSTOM_OBJECTS.md for the parameters and formulas.

#include "CustomObjects.h"
#include "ShapeObject.h"

#include "preview/LayerRasterizer.h"

#include <QLinearGradient>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <numbers>
#include <string>

namespace destiny::ui {

using model::EffectInfo;
using model::EffectParamInfo;
using model::EffectParamType;

namespace {

constexpr double kPi = std::numbers::pi;

// ---- descriptor helpers ----------------------------------------------------------------

EffectParamInfo num(const char* key, const char* label, double min, double max, double def, int decimals = 0,
                    const char* unit = "", double step = 1.0)
{
    EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = EffectParamType::Number;
    p.min = min;
    p.max = max;
    p.defaultValue = def;
    p.decimals = decimals;
    p.step = step;
    p.unit = unit;
    return p;
}

EffectParamInfo integer(const char* key, const char* label, double min, double max, double def, const char* unit = "")
{
    EffectParamInfo p = num(key, label, min, max, def, 0, unit);
    p.type = EffectParamType::Integer;
    return p;
}

EffectParamInfo color(const char* key, const char* label, std::uint32_t rgba)
{
    EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = EffectParamType::Color;
    p.min = 0;
    p.max = 4294967295.0;
    p.defaultValue = static_cast<double>(rgba);
    p.animatable = false;
    return p;
}

EffectParamInfo flag(const char* key, const char* label, bool def)
{
    EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = EffectParamType::Bool;
    p.min = 0;
    p.max = 1;
    p.defaultValue = def ? 1.0 : 0.0;
    p.animatable = false;
    return p;
}

EffectParamInfo choice(const char* key, const char* label, int def, std::vector<std::string> choices)
{
    EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = EffectParamType::Choice;
    p.min = 0;
    p.max = static_cast<double>(choices.size() - 1);
    p.defaultValue = def;
    p.choices = std::move(choices);
    p.animatable = false;
    return p;
}

EffectParamInfo text(const char* key, const char* label, const char* def)
{
    EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = EffectParamType::Text;
    p.defaultText = def;
    p.animatable = false;
    return p;
}

EffectParamInfo point(const char* key, const char* label, double x, double y)
{
    EffectParamInfo p = num(key, label, -100000, 100000, x, 0, "px");
    p.type = EffectParamType::Point;
    p.defaultY = y;
    p.ui = model::ParamUi::SpinBox;
    return p;
}

EffectParamInfo seedParam()
{
    EffectParamInfo p = integer("seed", "乱数シード", 0, 99999, 0);
    p.animatable = false;
    p.ui = model::ParamUi::SpinBox;
    return p;
}

EffectInfo info(const char* type, const char* name, const char* description, std::vector<EffectParamInfo> params)
{
    EffectInfo i;
    i.type = type;
    i.name = name;
    i.description = description;
    i.category = model::EffectCategory::Other;
    i.params = std::move(params);
    return i;
}

// ---- drawing helpers -------------------------------------------------------------------

/// Random generator stream for one object: (seed of the object + its seed value, item, field).
struct Rand {
    std::uint64_t seed;
    double operator()(std::int64_t item, std::int64_t field = 0) const { return hash01(seed, item, field); }
};

Rand randFor(const GeneratorInput& in)
{
    return {in.seed ^ (static_cast<std::uint64_t>(in.number("seed")) * 0x2545F4914F6CDD1Dull + 0x1234567ull)};
}

double halfW(const GeneratorInput& in)
{
    return in.frame.projectWidth / 2.0;
}

double halfH(const GeneratorInput& in)
{
    return in.frame.projectHeight / 2.0;
}

double wrap(double v, double range)
{
    return v - range * std::floor(v / range);
}

/// Soft round dot (radial gradient), additive where `add`.
void softDot(QPainter& p, QPointF c, double r, const QColor& col)
{
    QRadialGradient g(c, r);
    QColor edge = col;
    edge.setAlpha(0);
    g.setColorAt(0.0, col);
    g.setColorAt(1.0, edge);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(c, r, r);
}

/// Low-resolution field rendered into a canvas-size image, upscaled smoothly.
template <typename F>
RgbaImage fieldImage(const GeneratorInput& in, double step, F&& alphaAt, const QColor& col)
{
    const double sx = in.scaleX, sy = in.scaleY;
    const int w = std::clamp(static_cast<int>(std::ceil(2 * halfW(in) * sx)), 1, 16384);
    const int h = std::clamp(static_cast<int>(std::ceil(2 * halfH(in) * sy)), 1, 16384);
    // Sample every `step` image pixels (cheaper; the fields are smooth).
    const int lw = std::max(2, static_cast<int>(std::ceil(w / step)));
    const int lh = std::max(2, static_cast<int>(std::ceil(h / step)));
    QImage low(lw, lh, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < lh; ++y) {
        auto* row = reinterpret_cast<QRgb*>(low.scanLine(y));
        const double py = (static_cast<double>(y) + 0.5) / lh * 2 * halfH(in) - halfH(in);
        for (int x = 0; x < lw; ++x) {
            const double px = (static_cast<double>(x) + 0.5) / lw * 2 * halfW(in) - halfW(in);
            const double a = std::clamp(alphaAt(px, py), 0.0, 1.0) * col.alphaF();
            const int ai = static_cast<int>(std::lround(a * 255));
            row[x] = qRgba(col.red() * ai / 255, col.green() * ai / 255, col.blue() * ai / 255, ai);
        }
    }
    GeneratorCanvas canvas(halfW(in), halfH(in), sx, sy);
    QPainter& p = canvas.painter();
    p.resetTransform();
    p.drawImage(QRectF(0, 0, canvas.width(), canvas.height()), low);
    return canvas.finish();
}

// ---- 集中線 -----------------------------------------------------------------------------

RgbaImage focusLines(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const double amount = in.number("amount", 40);
    const double speed = in.number("speed", 25);
    const double inner = in.number("center", 100);
    const double width = in.number("width", 12);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    const int lines = static_cast<int>(std::lround(amount * 3));
    // The pattern changes `speed / 4` times a second (0 = still).
    const auto phase = static_cast<std::int64_t>(std::floor(in.seconds() * speed / 4.0));
    const double outer = std::hypot(halfW(in), halfH(in)) * 1.05;
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    p.setPen(Qt::NoPen);
    for (int i = 0; i < lines; ++i) {
        const double a = rnd(i, phase * 7 + 1) * 2 * kPi;
        const double r = inner * (0.6 + 0.9 * rnd(i, phase * 7 + 2));
        const double w = width * (0.2 + 0.8 * rnd(i, phase * 7 + 3));
        const QPointF dir(std::cos(a), std::sin(a));
        const QPointF side(-dir.y(), dir.x());
        QPolygonF tri;
        tri << dir * r << dir * outer + side * w << dir * outer - side * w;
        QLinearGradient g(dir * r, dir * outer);
        QColor clear = col;
        clear.setAlpha(0);
        g.setColorAt(0.0, clear);
        g.setColorAt(0.35, col);
        g.setColorAt(1.0, col);
        p.setBrush(g);
        p.drawPolygon(tri);
    }
    return canvas.finish();
}

// ---- 走直線 -----------------------------------------------------------------------------

RgbaImage speedLines(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const int count = static_cast<int>(in.number("amount", 60));
    const double speed = in.number("speed", 2000);
    const double angle = in.number("angle", 0) * kPi / 180.0;
    const double length = in.number("length", 400);
    const double width = in.number("width", 4);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    const QPointF dir(std::cos(angle), std::sin(angle));
    const QPointF side(-dir.y(), dir.x());
    const double reach = std::hypot(halfW(in), halfH(in)); // every line crosses the whole frame
    const double span = 2 * reach + 2 * length;
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    for (int i = 0; i < count; ++i) {
        const double lane = (rnd(i, 1) * 2 - 1) * reach;
        const double len = length * (0.4 + 0.6 * rnd(i, 2));
        const double v = speed * (0.6 + 0.8 * rnd(i, 3));
        const double along = wrap(rnd(i, 4) * span + v * in.seconds(), span) - reach - length;
        const QPointF head = dir * along + side * lane;
        const QPointF tail = head - dir * len;
        QLinearGradient g(tail, head);
        QColor clear = col;
        clear.setAlpha(0);
        g.setColorAt(0.0, clear);
        g.setColorAt(1.0, col);
        p.setPen(QPen(QBrush(g), width * (0.5 + rnd(i, 5)), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(tail, head);
    }
    return canvas.finish();
}

// ---- カウンター ---------------------------------------------------------------------------

std::string counterText(const GeneratorInput& in)
{
    const int type = static_cast<int>(in.number("type", 0));
    const double value = in.number("value", 0);
    const int decimals = static_cast<int>(in.number("decimals", 0));
    const int digits = static_cast<int>(in.number("digits", 0));
    char buf[128];
    if (type == 0) { // 数値
        std::snprintf(buf, sizeof buf, "%0*.*f", digits > 0 ? digits + (decimals > 0 ? decimals + 1 : 0) : 0, decimals,
                      value);
        std::string s = buf;
        if (in.number("comma", 0) > 0.5) {
            const bool negative = !s.empty() && s[0] == '-';
            const std::size_t start = negative ? 1 : 0;
            std::size_t dot = s.find('.');
            if (dot == std::string::npos) {
                dot = s.size();
            }
            for (std::ptrdiff_t i = static_cast<std::ptrdiff_t>(dot) - 3; i > static_cast<std::ptrdiff_t>(start); i -= 3) {
                s.insert(static_cast<std::size_t>(i), ",");
            }
        }
        return s;
    }
    // Times: the object's elapsed time plus the value (seconds), or frames.
    if (type == 3) {
        std::snprintf(buf, sizeof buf, "%0*lld", digits, static_cast<long long>(in.frame.localFrame + std::llround(value)));
        return buf;
    }
    const double total = std::max(0.0, in.seconds() + value);
    const auto whole = static_cast<long long>(std::floor(total));
    const long long h = whole / 3600, m = (whole / 60) % 60, sec = whole % 60;
    const auto ff = static_cast<long long>(std::floor((total - static_cast<double>(whole)) * in.frame.fps));
    if (type == 1) { // 時:分:秒
        std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld", h, m, sec);
    } else { // 分:秒.フレーム
        std::snprintf(buf, sizeof buf, "%02lld:%02lld.%02lld", h * 60 + m, sec, ff);
    }
    return buf;
}

RgbaImage counter(const GeneratorInput& in)
{
    model::TextStyle s;
    s.fontSize = in.number("size", 100);
    s.color = static_cast<std::uint32_t>(modelColor(in.number("color", 0xFFFFFFFF)).rgba());
    s.outline = in.number("outline", 1) > 0.5;
    s.outlineWidth = s.fontSize * 0.06;
    s.outlineColor = static_cast<std::uint32_t>(modelColor(in.number("outlineColor", 0x000000FF)).rgba());
    s.bold = true;
    const std::string font = in.values.textValue("font");
    if (!font.empty()) {
        s.fontFamily = font;
    }
    return rasterizeText(counterText(in), s, in.scaleX, in.scaleY);
}

// ---- レンズフレア ---------------------------------------------------------------------------

RgbaImage lensFlare(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const double brightness = in.number("brightness", 100) / 100.0;
    const double size = in.number("size", 100) / 100.0;
    const QPointF light(in.number("light.x", -500), in.number("light.y", -280));
    const QColor tint = modelColor(in.number("color", 0xFFD9A0FF));
    const int ghosts = static_cast<int>(in.number("ghosts", 8));
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    auto withAlpha = [&](QColor c, double a) {
        c.setAlphaF(static_cast<float>(std::clamp(a * brightness, 0.0, 1.0)));
        return c;
    };
    // Light source: a hot centre and a wide glow, and a horizontal streak.
    softDot(p, light, 380 * size, withAlpha(tint, 0.35));
    softDot(p, light, 90 * size, withAlpha(QColor(255, 255, 255), 0.95));
    p.save();
    p.translate(light);
    p.scale(1.0, 0.03);
    softDot(p, QPointF(0, 0), 900 * size, withAlpha(tint.lighter(120), 0.6));
    p.restore();
    // Ghosts along the line from the light through the frame centre.
    for (int i = 0; i < ghosts; ++i) {
        const double t = -0.6 + 2.2 * rnd(i, 1); // position on the line (0 = light, 1 = centre, 2 = mirror)
        const QPointF c = light * (1.0 - t);
        const double r = (20 + 140 * rnd(i, 2)) * size;
        QColor gc = QColor::fromHsvF(static_cast<float>(wrap(0.08 + 0.5 * rnd(i, 3), 1.0)), 0.6f, 1.0f);
        if (rnd(i, 4) < 0.5) { // ring
            QRadialGradient g(c, r);
            g.setColorAt(0.0, withAlpha(gc, 0.0));
            g.setColorAt(0.8, withAlpha(gc, 0.18));
            g.setColorAt(1.0, withAlpha(gc, 0.0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(c, r, r);
        } else {
            softDot(p, c, r, withAlpha(gc, 0.22));
        }
    }
    return canvas.finish();
}

// ---- 雲 -------------------------------------------------------------------------------------

RgbaImage clouds(const GeneratorInput& in)
{
    const double amount = in.number("amount", 50) / 100.0;
    const double scale = std::max(10.0, in.number("scale", 400));
    const double speed = in.number("speed", 40);
    const double angle = in.number("angle", 0) * kPi / 180.0;
    const double soft = std::max(0.01, in.number("softness", 50) / 100.0 * 0.4);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    const std::uint64_t seed = randFor(in).seed;
    const double t = in.seconds();
    const double ox = std::cos(angle) * speed * t, oy = std::sin(angle) * speed * t;
    const double threshold = 1.0 - amount;
    auto alpha = [&](double x, double y) {
        double v = 0, a = 0.5, f = 1.0 / scale, norm = 0;
        for (int o = 0; o < 5; ++o) {
            v += a * valueNoise((x - ox) * f, (y - oy) * f, t * 0.05 * (o + 1), seed + static_cast<std::uint64_t>(o));
            norm += a;
            a *= 0.5;
            f *= 2.0;
        }
        v /= norm;
        const double k = std::clamp((v - threshold + soft) / (2 * soft), 0.0, 1.0);
        return k * k * (3 - 2 * k);
    };
    return fieldImage(in, in.draft ? 8.0 : 4.0, alpha, col);
}

// ---- 星 -------------------------------------------------------------------------------------

RgbaImage stars(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const int count = static_cast<int>(in.number("amount", 200));
    const double size = in.number("size", 4);
    const double twinkle = in.number("twinkle", 60) / 100.0;
    const double speed = in.number("speed", 100) / 100.0;
    const bool cross = in.number("cross", 1) > 0.5;
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    for (int i = 0; i < count; ++i) {
        const QPointF c((rnd(i, 1) * 2 - 1) * halfW(in), (rnd(i, 2) * 2 - 1) * halfH(in));
        const double s = size * (0.3 + 1.2 * rnd(i, 3) * rnd(i, 3));
        const double flicker = 0.5 + 0.5 * std::sin(2 * kPi * (in.seconds() * speed * (0.3 + rnd(i, 4)) + rnd(i, 5)));
        const double light = 1.0 - twinkle * flicker;
        QColor c1 = col;
        c1.setAlphaF(static_cast<float>(std::clamp(light * col.alphaF(), 0.0, 1.0)));
        softDot(p, c, s * 2.0, c1);
        if (cross && s > size * 0.8) {
            QColor c2 = c1;
            c2.setAlphaF(c1.alphaF() * 0.5f);
            for (int k = 0; k < 2; ++k) {
                p.save();
                p.translate(c);
                p.rotate(45.0 + 90.0 * k);
                p.scale(1.0, 0.08);
                softDot(p, QPointF(0, 0), s * 7, c2);
                p.restore();
            }
        }
    }
    return canvas.finish();
}

// ---- 雪 / 雨 -------------------------------------------------------------------------------

RgbaImage snow(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const int count = static_cast<int>(in.number("amount", 200));
    const double size = in.number("size", 10);
    const double speed = in.number("speed", 120);
    const double wind = in.number("wind", 30);
    const double sway = in.number("sway", 30);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    const double margin = size * 4 + sway;
    const double w = 2 * halfW(in) + 2 * margin, h = 2 * halfH(in) + 2 * margin;
    const double t = in.seconds();
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    for (int i = 0; i < count; ++i) {
        const double depth = 0.4 + 0.6 * rnd(i, 1); // far flakes are smaller and slower
        const double y = wrap(rnd(i, 2) * h + speed * depth * t, h) - h / 2;
        const double x = wrap(rnd(i, 3) * w + wind * depth * t +
                                  sway * std::sin(t * (0.8 + rnd(i, 4)) * 2.0 + rnd(i, 5) * 2 * kPi),
                              w) -
                         w / 2;
        QColor c = col;
        c.setAlphaF(static_cast<float>(col.alphaF() * (0.5 + 0.5 * depth)));
        softDot(p, QPointF(x, y), size * depth, c);
    }
    return canvas.finish();
}

RgbaImage rain(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const int count = static_cast<int>(in.number("amount", 300));
    const double length = in.number("length", 60);
    const double speed = in.number("speed", 1500);
    const double angle = in.number("angle", 10) * kPi / 180.0;
    const double width = in.number("width", 2.5);
    const QColor col = modelColor(in.number("color", 0xD8E6FFD0));
    const QPointF dir(std::sin(angle), std::cos(angle)); // falling direction (angle from vertical)
    const double margin = length * 2;
    const double w = 2 * halfW(in) + 2 * margin + std::abs(dir.x()) * 2 * halfH(in);
    const double h = 2 * halfH(in) + 2 * margin;
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    for (int i = 0; i < count; ++i) {
        const double depth = 0.5 + 0.5 * rnd(i, 1);
        const double travel = speed * depth * in.seconds();
        const double y = wrap(rnd(i, 2) * h + travel * dir.y(), h) - h / 2;
        const double x = wrap(rnd(i, 3) * w + travel * dir.x(), w) - w / 2;
        const QPointF head(x, y);
        const QPointF tail = head - dir * length * depth;
        QLinearGradient g(tail, head);
        QColor clear = col;
        clear.setAlpha(0);
        g.setColorAt(0.0, clear);
        g.setColorAt(1.0, col);
        p.setPen(QPen(QBrush(g), width * depth, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(tail, head);
    }
    return canvas.finish();
}

// ---- ランダム小物配置(カメラ制御) ------------------------------------------------------------

void drawShape(QPainter& p, int shape, QPointF c, double r, double rotation, const QColor& col)
{
    p.save();
    p.translate(c);
    p.rotate(rotation);
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    switch (shape) {
    case 1: p.drawRect(QRectF(-r, -r, 2 * r, 2 * r)); break;
    case 2: { // star
        QPolygonF star;
        for (int k = 0; k < 10; ++k) {
            const double a = -kPi / 2 + k * kPi / 5;
            const double rr = k % 2 == 0 ? r : r * 0.45;
            star << QPointF(std::cos(a) * rr, std::sin(a) * rr);
        }
        p.drawPolygon(star);
        break;
    }
    case 3: {
        QPolygonF tri;
        for (int k = 0; k < 3; ++k) {
            const double a = -kPi / 2 + k * 2 * kPi / 3;
            tri << QPointF(std::cos(a) * r, std::sin(a) * r);
        }
        p.drawPolygon(tri);
        break;
    }
    default: p.drawEllipse(QPointF(0, 0), r, r); break;
    }
    p.restore();
}

RgbaImage randomObjects(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const int count = static_cast<int>(in.number("amount", 120));
    const double rx = in.number("rangeX", 2000) / 2, ry = in.number("rangeY", 1200) / 2,
                 rz = in.number("rangeZ", 2000) / 2;
    const double size = in.number("size", 30);
    const int shape = static_cast<int>(in.number("shape", 0));
    const bool spin = in.number("spin", 1) > 0.5;
    const double spinSpeed = in.number("spinSpeed", 30);
    const double variation = in.number("variation", 40) / 100.0;
    const QColor base = modelColor(in.number("color", 0x80C0FFFF));
    struct Item {
        QPointF at;
        double r;
        double depth;
        double rot;
        QColor col;
    };
    std::vector<Item> items;
    items.reserve(static_cast<std::size_t>(count));
    const auto& cam = in.frame.camera;
    for (int i = 0; i < count; ++i) {
        const double x = (rnd(i, 1) * 2 - 1) * rx, y = (rnd(i, 2) * 2 - 1) * ry, z = (rnd(i, 3) * 2 - 1) * rz;
        const double r = size * (0.5 + rnd(i, 4));
        const double rot = spin ? rnd(i, 5) * 360 + spinSpeed * in.seconds() * (rnd(i, 6) * 2 - 1) : 0.0;
        QColor c = QColor::fromHsvF(
            static_cast<float>(wrap(base.hueF() + variation * (rnd(i, 7) - 0.5), 1.0)),
            static_cast<float>(std::clamp(base.saturationF() + variation * (rnd(i, 8) - 0.5), 0.0, 1.0)),
            static_cast<float>(std::clamp(base.valueF() + variation * (rnd(i, 9) - 0.5), 0.0, 1.0)), base.alphaF());
        if (cam) {
            // Through the camera: canvas pixels (the picture is the canvas).
            const double s = in.frame.canvasScale;
            const render::Vec3 world{cam->position.x + x * s, cam->position.y + y * s, cam->position.z + z * s};
            const render::Vec3 eye = cam->view.transformPoint(world);
            const auto pt = render::projectPoint(cam->projection, eye);
            const auto edge = render::projectPoint(cam->projection, render::Vec3{eye.x + r * s, eye.y, eye.z});
            if (!pt || !edge) {
                continue;
            }
            const double pr = std::hypot((*edge)[0] - (*pt)[0], (*edge)[1] - (*pt)[1]);
            const double depth = std::sqrt(eye.x * eye.x + eye.y * eye.y + eye.z * eye.z);
            items.push_back({QPointF((*pt)[0] - in.frame.canvasWidth / 2.0, (*pt)[1] - in.frame.canvasHeight / 2.0), pr,
                             depth, rot, c});
        } else {
            // No camera: a simple perspective from 1000 px in front.
            const double k = 1000.0 / std::max(50.0, 1000.0 + z);
            items.push_back({QPointF(x * k, y * k), r * k, 1000.0 + z, rot, c});
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
    // Camera: canvas-size picture in canvas pixels; else project pixels.
    const bool canvasSpace = cam.has_value();
    GeneratorCanvas canvas(canvasSpace ? in.frame.canvasWidth / 2.0 : halfW(in) * 1.2,
                           canvasSpace ? in.frame.canvasHeight / 2.0 : halfH(in) * 1.2, canvasSpace ? 1.0 : in.scaleX,
                           canvasSpace ? 1.0 : in.scaleY);
    QPainter& p = canvas.painter();
    for (const Item& it : items) {
        drawShape(p, shape, it.at, it.r, it.rot, it.col);
    }
    return canvas.finish();
}

// ---- ライン(移動軌跡) ----------------------------------------------------------------------

RgbaImage lineTrail(const GeneratorInput& in)
{
    const double width = in.number("width", 8);
    const bool fade = in.number("fade", 1) > 0.5;
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    const auto& trail = in.frame.trail;
    double ext = width;
    for (const auto& pt : trail) {
        ext = std::max({ext, std::abs(pt[0]) + width, std::abs(pt[1]) + width});
    }
    GeneratorCanvas canvas(ext, ext, in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    if (trail.size() >= 2) {
        const std::size_t n = trail.size();
        for (std::size_t i = 1; i < n; ++i) {
            QColor c = col;
            if (fade) {
                c.setAlphaF(static_cast<float>(col.alphaF() * static_cast<double>(i) / static_cast<double>(n - 1)));
            }
            p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(trail[i - 1][0], trail[i - 1][1]), QPointF(trail[i][0], trail[i][1]));
        }
    }
    // The head (where the object is now).
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawEllipse(QPointF(0, 0), width * 0.5, width * 0.5);
    return canvas.finish();
}

// ---- 扇型 / 多角形 ------------------------------------------------------------------------

RgbaImage fan(const GeneratorInput& in)
{
    const double radius = std::max(1.0, in.number("radius", 100));
    const double sweep = in.number("angle", 90);
    const double start = in.number("start", 0);
    const double thickness = in.number("thickness", 0);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    GeneratorCanvas canvas(radius + 2, radius + 2, in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    const QRectF outer(-radius, -radius, 2 * radius, 2 * radius);
    // 0° points up, angles clockwise (like the object's rotation).
    const double qtStart = 90.0 - start;
    QPainterPath path;
    if (thickness <= 0 || thickness >= radius) {
        path.moveTo(0, 0);
        path.arcTo(outer, qtStart, -sweep);
        path.closeSubpath();
    } else {
        const double ri = radius - thickness;
        const QRectF innerRect(-ri, -ri, 2 * ri, 2 * ri);
        path.arcMoveTo(outer, qtStart);
        path.arcTo(outer, qtStart, -sweep);
        path.arcTo(innerRect, qtStart - sweep, sweep);
        path.closeSubpath();
    }
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawPath(path);
    return canvas.finish();
}

RgbaImage polygon(const GeneratorInput& in)
{
    const int vertices = std::clamp(static_cast<int>(in.number("vertices", 5)), 3, 64);
    const double radius = std::max(1.0, in.number("radius", 100));
    const double line = in.number("line", 0);
    const double dent = std::clamp(in.number("dent", 0) / 100.0, 0.0, 0.95);
    const QColor col = modelColor(in.number("color", 0xFFFFFFFF));
    GeneratorCanvas canvas(radius + line + 2, radius + line + 2, in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    QPolygonF poly;
    const int points = dent > 0 ? vertices * 2 : vertices;
    for (int k = 0; k < points; ++k) {
        const double a = -kPi / 2 + k * 2 * kPi / points;
        const double r = dent > 0 && k % 2 == 1 ? radius * (1.0 - dent) : radius;
        poly << QPointF(std::cos(a) * r, std::sin(a) * r);
    }
    if (line > 0) {
        p.setPen(QPen(col, line, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(col);
    }
    p.drawPolygon(poly);
    return canvas.finish();
}

// ---- 周辺ボケ光量 --------------------------------------------------------------------------

RgbaImage vignette(const GeneratorInput& in)
{
    const double strength = in.number("strength", 60) / 100.0;
    const double range = in.number("radius", 70) / 100.0;
    const double softness = std::max(0.01, in.number("softness", 50) / 100.0);
    const bool ellipse = in.number("ellipse", 1) > 0.5;
    const QColor col = modelColor(in.number("color", 0x000000FF));
    GeneratorCanvas canvas(halfW(in), halfH(in), in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    const double diag = std::hypot(halfW(in), halfH(in));
    p.save();
    if (ellipse) {
        p.scale(halfW(in) / diag * std::sqrt(2.0), halfH(in) / diag * std::sqrt(2.0));
    }
    QRadialGradient g(QPointF(0, 0), diag);
    QColor clear = col;
    clear.setAlpha(0);
    QColor dark = col;
    dark.setAlphaF(static_cast<float>(std::clamp(strength * col.alphaF(), 0.0, 1.0)));
    const double inner = std::clamp(range - softness / 2, 0.0, 0.999);
    const double outer = std::clamp(range + softness / 2, inner + 0.001, 1.0);
    g.setColorAt(0.0, clear);
    g.setColorAt(inner, clear);
    g.setColorAt(outer, dark);
    g.setColorAt(1.0, dark);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    const double big = diag * 2;
    p.drawRect(QRectF(-big, -big, 2 * big, 2 * big));
    p.restore();
    return canvas.finish();
}

// ---- フレア -----------------------------------------------------------------------------------

RgbaImage flare(const GeneratorInput& in)
{
    const Rand rnd = randFor(in);
    const double brightness = in.number("brightness", 100) / 100.0;
    const double size = std::max(1.0, in.number("size", 120));
    const int rays = static_cast<int>(in.number("rays", 6));
    const double rayLength = in.number("rayLength", 400);
    const double rotation = in.number("rotation", 0);
    const QColor col = modelColor(in.number("color", 0xFFE8C0FF));
    const double ext = std::max(size * 2, rayLength) + 4;
    GeneratorCanvas canvas(ext, ext, in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    auto a = [&](QColor c, double v) {
        c.setAlphaF(static_cast<float>(std::clamp(v * brightness * col.alphaF(), 0.0, 1.0)));
        return c;
    };
    softDot(p, QPointF(0, 0), size * 2, a(col, 0.45));
    softDot(p, QPointF(0, 0), size * 0.5, a(QColor(255, 255, 255), 1.0));
    for (int i = 0; i < rays; ++i) {
        p.save();
        p.rotate(rotation + 360.0 * i / std::max(1, rays) + (rnd(i, 1) - 0.5) * 8.0);
        const double len = rayLength * (0.6 + 0.4 * rnd(i, 2));
        p.scale(1.0, 0.025 + 0.02 * rnd(i, 3));
        softDot(p, QPointF(0, 0), len, a(col.lighter(115), 0.8));
        p.restore();
    }
    // A faint ring.
    QRadialGradient ring(QPointF(0, 0), size * 1.6);
    ring.setColorAt(0.0, a(col, 0));
    ring.setColorAt(0.85, a(col, 0.12));
    ring.setColorAt(1.0, a(col, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(ring);
    p.drawEllipse(QPointF(0, 0), size * 1.6, size * 1.6);
    return canvas.finish();
}

// ---- 水面 -----------------------------------------------------------------------------------

RgbaImage water(const GeneratorInput& in)
{
    const double scale = std::max(10.0, in.number("scale", 220));
    const double speed = in.number("speed", 50) / 100.0;
    const double brightness = in.number("brightness", 70) / 100.0;
    const QColor col = modelColor(in.number("color", 0xC8F0FFFF));
    const double t = in.seconds() * speed;
    const std::uint64_t seed = randFor(in).seed;
    // Caustics: two noise fields drifting apart; bright thin lines where they
    // are equal (a network like light on a pool floor).
    auto fbm = [&](double x, double y, double z, std::uint64_t sd) {
        double v = 0, amp = 0.5, f = 1.0, norm = 0;
        for (int o = 0; o < 2; ++o) {
            v += amp * valueNoise(x * f, y * f, z, sd + static_cast<std::uint64_t>(o) * 977);
            norm += amp;
            amp *= 0.5;
            f *= 2.0;
        }
        return v / norm;
    };
    auto alpha = [&](double x, double y) {
        const double u = x / scale, v = y / scale;
        const double n1 = fbm(u + t * 0.31, v + t * 0.17, t * 0.4, seed);
        const double n2 = fbm(u * 1.13 - t * 0.23 + 5.1, v * 1.13 + t * 0.29 + 1.7, t * 0.35, seed + 99991);
        const double c = std::pow(std::max(0.0, 1.0 - std::abs(n1 - n2) * 5.0), 2.5);
        return c * brightness * 1.4;
    };
    return fieldImage(in, in.draft ? 6.0 : 3.0, alpha, col);
}

} // namespace

void registerBuiltinCustomObjects()
{
    static std::once_flag once;
    std::call_once(once, [] {
        struct Def {
            EffectInfo info;
            GeneratorFunction draw;
        };
        std::vector<Def> defs;
        defs.push_back({info("custom.focusLines", "集中線", "画面の外から中心へ向かう線（漫画の集中線）",
                             {num("amount", "濃さ", 0, 100, 40, 1, "", 0.5), num("speed", "速さ", 0, 100, 25, 1),
                              num("center", "中心幅", 0, 2000, 100, 0, "px"), num("width", "線の太さ", 1, 200, 12, 0, "px"),
                              color("color", "色", 0xFFFFFFFF), seedParam()}),
                        focusLines});
        defs.push_back({info("custom.speedLines", "走直線", "一方向へ流れる線（スピード感の演出）",
                             {num("amount", "本数", 1, 500, 60), num("speed", "速さ", 0, 20000, 2000, 0, "px/秒", 10),
                              num("angle", "角度", -360, 360, 0, 1, "°"), num("length", "長さ", 1, 5000, 400, 0, "px"),
                              num("width", "太さ", 0.5, 50, 4, 1, "px", 0.5), color("color", "色", 0xFFFFFFFF),
                              seedParam()}),
                        speedLines});
        {
            EffectParamInfo value = num("value", "値", -1e9, 1e9, 0, 2, "", 1);
            value.ui = model::ParamUi::SpinBox;
            defs.push_back({info("custom.counter", "カウンター",
                                 "数値や経過時間を表示する。値にキーフレームを打つと数え上げになる",
                                 {value,
                                  choice("type", "表示", 0, {"数値", "時:分:秒（経過時間＋値の秒）", "分:秒.フレーム（経過時間＋値の秒）",
                                                              "フレーム数（経過＋値）"}),
                                  integer("decimals", "小数点以下", 0, 6, 0, "桁"), integer("digits", "ゼロ埋め", 0, 12, 0, "桁"),
                                  flag("comma", "3桁区切り", false), num("size", "サイズ", 1, 2000, 100, 0, "px"),
                                  color("color", "色", 0xFFFFFFFF), flag("outline", "縁取り", true),
                                  color("outlineColor", "縁の色", 0x000000FF), text("font", "フォント（空なら既定）", "")}),
                            counter});
        }
        defs.push_back({info("custom.lensFlare", "レンズフレア", "光源とレンズの反射（ゴースト）。加算の合成モードと合わせると自然",
                             {num("brightness", "明るさ", 0, 400, 100, 0, "%"), num("size", "大きさ", 1, 1000, 100, 0, "%"),
                              point("light", "光源の位置", -500, -280), integer("ghosts", "ゴーストの数", 0, 40, 8),
                              color("color", "色", 0xFFD9A0FF), seedParam()}),
                        lensFlare});
        defs.push_back({info("custom.clouds", "雲", "流れる雲（ノイズ）",
                             {num("amount", "量", 0, 100, 50, 0, "%"), num("scale", "大きさ", 10, 5000, 400, 0, "px"),
                              num("speed", "速さ", -5000, 5000, 40, 0, "px/秒"), num("angle", "流れる向き", -360, 360, 0, 0, "°"),
                              num("softness", "柔らかさ", 1, 100, 50, 0, "%"), color("color", "色", 0xFFFFFFFF),
                              seedParam()}),
                        clouds});
        defs.push_back({info("custom.stars", "星", "瞬く星空",
                             {num("amount", "数", 0, 3000, 200), num("size", "大きさ", 0.5, 100, 4, 1, "px", 0.5),
                              num("twinkle", "瞬きの強さ", 0, 100, 60, 0, "%"), num("speed", "瞬きの速さ", 0, 1000, 100, 0, "%"),
                              flag("cross", "光芒", true), color("color", "色", 0xFFFFFFFF), seedParam()}),
                        stars});
        defs.push_back({info("custom.snow", "雪", "降る雪",
                             {num("amount", "量", 0, 5000, 200), num("size", "大きさ", 0.5, 200, 10, 1, "px", 0.5),
                              num("speed", "落ちる速さ", 0, 5000, 120, 0, "px/秒"), num("wind", "風", -5000, 5000, 30, 0, "px/秒"),
                              num("sway", "揺れ", 0, 500, 30, 0, "px"), color("color", "色", 0xFFFFFFFF), seedParam()}),
                        snow});
        defs.push_back({info("custom.rain", "雨", "降る雨",
                             {num("amount", "量", 0, 5000, 300), num("length", "長さ", 1, 1000, 60, 0, "px"),
                              num("speed", "速さ", 0, 20000, 1500, 0, "px/秒", 10), num("angle", "角度", -80, 80, 10, 1, "°"),
                              num("width", "太さ", 0.5, 20, 2.5, 1, "px", 0.5), color("color", "色", 0xD8E6FFD0), seedParam()}),
                        rain});
        {
            EffectInfo i = info("custom.randomObjects", "ランダム小物配置(カメラ制御)",
                                "空間に小物をランダムに置く。拡張描画にするとカメラ制御の視点で見える",
                                {num("amount", "数", 1, 2000, 120), num("rangeX", "範囲 X", 0, 20000, 2000, 0, "px"),
                                 num("rangeY", "範囲 Y", 0, 20000, 1200, 0, "px"), num("rangeZ", "範囲 Z", 0, 20000, 2000, 0, "px"),
                                 num("size", "大きさ", 1, 1000, 30, 0, "px"),
                                 choice("shape", "形", 0, {"円", "四角", "星", "三角"}), flag("spin", "回転", true),
                                 num("spinSpeed", "回転の速さ", 0, 3600, 30, 0, "°/秒"),
                                 num("variation", "色のばらつき", 0, 100, 40, 0, "%"), color("color", "色", 0x80C0FFFF),
                                 seedParam()});
            i.generatorCamera = true;
            defs.push_back({std::move(i), randomObjects});
        }
        {
            EffectInfo i = info("custom.lineTrail", "ライン(移動軌跡)", "オブジェクトが動いた跡を線で描く（位置にキーフレームや移動方法を設定して使う）",
                                {num("length", "軌跡の長さ", 1, 600, 30, 0, "フレーム"),
                                 num("width", "太さ", 0.5, 200, 8, 1, "px", 0.5), flag("fade", "末尾を薄く", true),
                                 color("color", "色", 0xFFFFFFFF)});
            i.generatorTrail = true;
            defs.push_back({std::move(i), lineTrail});
        }
        defs.push_back({info("custom.fan", "扇型", "扇形・円弧",
                             {num("radius", "半径", 1, 5000, 100, 0, "px"), num("angle", "中心角", 0, 360, 90, 1, "°"),
                              num("start", "開始角", -360, 360, 0, 1, "°"), num("thickness", "幅（0で塗りつぶし）", 0, 5000, 0, 0, "px"),
                              color("color", "色", 0xFFFFFFFF)}),
                        fan});
        defs.push_back({info("custom.polygon", "多角形", "正多角形・星形",
                             {integer("vertices", "頂点数", 3, 64, 5), num("radius", "半径", 1, 5000, 100, 0, "px"),
                              num("line", "線の幅（0で塗りつぶし）", 0, 1000, 0, 0, "px"),
                              num("dent", "へこみ（星形）", 0, 95, 0, 0, "%"), color("color", "色", 0xFFFFFFFF)}),
                        polygon});
        defs.push_back({info("custom.vignette", "周辺ボケ光量", "画面の周辺を暗くする（ビネット）",
                             {num("strength", "強さ", 0, 100, 60, 0, "%"), num("radius", "範囲", 0, 100, 70, 0, "%"),
                              num("softness", "ぼかし", 1, 100, 50, 0, "%"), flag("ellipse", "画面に合わせた楕円", true),
                              color("color", "色", 0x000000FF)}),
                        vignette});
        defs.push_back({info("custom.flare", "フレア", "光源の輝きと光芒",
                             {num("brightness", "明るさ", 0, 400, 100, 0, "%"), num("size", "大きさ", 1, 2000, 120, 0, "px"),
                              integer("rays", "光芒の数", 0, 64, 6), num("rayLength", "光芒の長さ", 0, 10000, 400, 0, "px"),
                              num("rotation", "回転", -36000, 36000, 0, 1, "°"), color("color", "色", 0xFFE8C0FF),
                              seedParam()}),
                        flare});
        defs.push_back({info("custom.water", "水面", "水面や水底のゆらめく光（コースティクス）",
                             {num("scale", "波の大きさ", 10, 5000, 220, 0, "px"), num("speed", "速さ", 0, 1000, 50, 0, "%"),
                              num("brightness", "明るさ", 0, 200, 70, 0, "%"), color("color", "色", 0xC8F0FFFF),
                              seedParam()}),
                        water});
        for (auto& d : defs) {
            const std::string type = d.info.type;
            if (const std::string err = registerGenerator(std::move(d.info), std::move(d.draw)); !err.empty()) {
                std::fprintf(stderr, "custom object %s: %s\n", type.c_str(), err.c_str());
            }
        }
    });
    registerShapeObject();
}

} // namespace destiny::ui
