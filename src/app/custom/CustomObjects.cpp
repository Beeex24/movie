#include "CustomObjects.h"

#include "destiny/model/EffectRegistry.h"

#include <QFont>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>

namespace destiny::ui {

namespace {

struct GeneratorTable {
    std::shared_mutex mutex;
    std::map<std::string, std::unique_ptr<GeneratorFunction>, std::less<>> functions;
    std::vector<std::string> order;
};

GeneratorTable& table()
{
    static GeneratorTable t;
    return t;
}

} // namespace

std::string registerGenerator(model::EffectInfo info, GeneratorFunction draw)
{
    info.target = model::EffectTarget::Generator;
    const std::string type = info.type;
    if (std::string err = model::effectRegistry().add(std::move(info)); !err.empty()) {
        return err;
    }
    GeneratorTable& t = table();
    const std::unique_lock lock(t.mutex);
    t.functions[type] = std::make_unique<GeneratorFunction>(std::move(draw));
    t.order.push_back(type);
    return {};
}

std::string registerGeneratorDrawing(const std::string& type, GeneratorFunction draw)
{
    const model::EffectInfo* info = model::findEffectInfo(type);
    if (!info || info->target != model::EffectTarget::Generator) {
        return "生成の種類が登録されていません: " + type;
    }
    GeneratorTable& t = table();
    const std::unique_lock lock(t.mutex);
    if (t.functions.count(type) == 0) {
        t.order.push_back(type);
    }
    t.functions[type] = std::make_unique<GeneratorFunction>(std::move(draw));
    return {};
}

const GeneratorFunction* findGenerator(std::string_view type)
{
    GeneratorTable& t = table();
    const std::shared_lock lock(t.mutex);
    const auto it = t.functions.find(type);
    return it == t.functions.end() ? nullptr : it->second.get();
}

std::vector<const model::EffectInfo*> generatorCatalog()
{
    std::vector<std::string> order;
    {
        GeneratorTable& t = table();
        const std::shared_lock lock(t.mutex);
        order = t.order;
    }
    std::vector<const model::EffectInfo*> out;
    for (const auto& type : order) {
        if (const auto* info = model::findEffectInfo(type)) {
            out.push_back(info);
        }
    }
    return out;
}

GeneratorCanvas::GeneratorCanvas(double halfW, double halfH, double sx, double sy)
    : m_image(std::clamp(static_cast<int>(std::ceil(2.0 * std::max(0.5, halfW) * sx)), 1, 16384),
              std::clamp(static_cast<int>(std::ceil(2.0 * std::max(0.5, halfH) * sy)), 1, 16384),
              QImage::Format_ARGB32_Premultiplied)
{
    m_image.fill(Qt::transparent);
    m_painter.begin(&m_image);
    m_painter.setRenderHint(QPainter::Antialiasing, true);
    m_painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    m_painter.translate(m_image.width() / 2.0, m_image.height() / 2.0);
    m_painter.scale(sx, sy);
}

RgbaImage GeneratorCanvas::finish()
{
    if (m_painter.isActive()) {
        m_painter.end();
    }
    const QImage img = m_image.convertToFormat(QImage::Format_RGBA8888); // straight alpha
    RgbaImage out(img.width(), img.height(), 0, 0, 0, 0);
    const auto rowBytes = static_cast<std::size_t>(img.width()) * 4;
    for (int y = 0; y < img.height(); ++y) {
        std::memcpy(out.pixel(0, y), img.constScanLine(y), rowBytes);
    }
    return out;
}

double hash01(std::uint64_t seed, std::int64_t a, std::int64_t b) noexcept
{
    std::uint64_t x = seed ^ (static_cast<std::uint64_t>(a) * 0x9E3779B97F4A7C15ull) ^
                      (static_cast<std::uint64_t>(b) * 0xC2B2AE3D27D4EB4Full);
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return static_cast<double>(x >> 11) / 9007199254740992.0;
}

double valueNoise(double x, double y, double z, std::uint64_t seed) noexcept
{
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    const double u = fade(x - fx), v = fade(y - fy), w = fade(z - fz);
    auto corner = [&](std::int64_t dx, std::int64_t dy, std::int64_t dz) {
        return hash01(seed + static_cast<std::uint64_t>(iz + dz) * 0x51ED27ull, ix + dx, (iy + dy) * 73856093);
    };
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    const double x00 = lerp(corner(0, 0, 0), corner(1, 0, 0), u);
    const double x10 = lerp(corner(0, 1, 0), corner(1, 1, 0), u);
    const double x01 = lerp(corner(0, 0, 1), corner(1, 0, 1), u);
    const double x11 = lerp(corner(0, 1, 1), corner(1, 1, 1), u);
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
}

QColor modelColor(double rgba, double alpha)
{
    const auto v = static_cast<std::uint32_t>(std::clamp(rgba, 0.0, 4294967295.0));
    QColor c(static_cast<int>((v >> 24) & 0xFF), static_cast<int>((v >> 16) & 0xFF), static_cast<int>((v >> 8) & 0xFF));
    c.setAlphaF(static_cast<float>(std::clamp(static_cast<double>(v & 0xFF) / 255.0 * alpha, 0.0, 1.0)));
    return c;
}

RgbaImage errorCard(const std::string& title, const std::string& message, int width, int height)
{
    QImage img(std::max(1, width), std::max(1, height), QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(0x60, 0x18, 0x18, 0xE0));
    {
        QPainter p(&img);
        p.setPen(QPen(QColor(0xFF, 0x70, 0x70), 3));
        p.drawRect(img.rect().adjusted(1, 1, -2, -2));
        QFont f;
        f.setFamilies({QStringLiteral("Yu Gothic UI"), QStringLiteral("Meiryo"), QStringLiteral("Noto Sans CJK JP")});
        f.setPixelSize(std::clamp(height / 14, 9, 28));
        f.setBold(true);
        p.setFont(f);
        p.setPen(Qt::white);
        const QRect inner = img.rect().adjusted(12, 10, -12, -10);
        p.drawText(inner, Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, QString::fromStdString(title));
        f.setBold(false);
        f.setPixelSize(std::clamp(height / 20, 8, 20));
        p.setFont(f);
        p.drawText(inner.adjusted(0, f.pixelSize() * 2 + 6, 0, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap,
                   QString::fromStdString(message));
    }
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    RgbaImage out(rgba.width(), rgba.height(), 0, 0, 0, 0);
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(out.pixel(0, y), rgba.constScanLine(y), static_cast<std::size_t>(rgba.width()) * 4);
    }
    return out;
}

RgbaImage generateLayer(const render::Layer& layer)
{
    const auto& g = layer.generatorFrame;
    const int cardW = std::max(1, static_cast<int>(std::lround(480.0 * layer.textScaleX)));
    const int cardH = std::max(1, static_cast<int>(std::lround(160.0 * layer.textScaleY)));
    if (!layer.generator) {
        return errorCard("カスタムオブジェクト", "種類が設定されていません", cardW, cardH);
    }
    const GeneratorFunction* draw = findGenerator(layer.generator->type);
    if (!draw) {
        return errorCard("カスタムオブジェクトが見つかりません",
                         layer.generator->type + "\nスクリプトのファイルが scripts フォルダにあるか確認してください", cardW,
                         cardH);
    }
    const GeneratorInput in{*layer.generator,   g, std::max(1e-6, layer.textScaleX), std::max(1e-6, layer.textScaleY),
                            layer.effectContext.seed, layer.effectContext.draft};
    try {
        return (*draw)(in);
    } catch (const std::exception& e) {
        return errorCard("カスタムオブジェクトのエラー", e.what(), cardW, cardH);
    }
}

} // namespace destiny::ui
