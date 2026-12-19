#include "LayerRasterizer.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace destiny::ui {

namespace {

RgbaImage toRgba(const QImage& src)
{
    const QImage img = src.convertToFormat(QImage::Format_RGBA8888); // straight alpha
    RgbaImage out(img.width(), img.height(), 0, 0, 0, 0);
    const auto rowBytes = static_cast<std::size_t>(img.width()) * 4;
    for (int y = 0; y < img.height(); ++y) {
        std::memcpy(out.pixel(0, y), img.constScanLine(y), rowBytes);
    }
    return out;
}

QColor argb(std::uint32_t v)
{
    return QColor::fromRgba(v); // QRgb is 0xAARRGGBB as well
}

QFont uiFont(int pixelSize, bool bold)
{
    QFont f;
    f.setFamilies({QStringLiteral("Yu Gothic UI"), QStringLiteral("Meiryo"), QStringLiteral("Noto Sans CJK JP"),
                   QStringLiteral("Segoe UI")});
    f.setPixelSize(std::max(1, pixelSize));
    f.setBold(bold);
    return f;
}

/// Builds the text outline in project pixels with (0,0) at the block centre.
QPainterPath textPath(const QString& text, const model::TextStyle& s)
{
    QFont font;
    font.setFamilies({QString::fromStdString(s.fontFamily), QStringLiteral("Yu Gothic UI"),
                      QStringLiteral("Noto Sans CJK JP")});
    // Paths are built at a large size and scaled, so hinting never distorts them.
    font.setPixelSize(std::max(1, static_cast<int>(std::lround(s.fontSize))));
    font.setBold(s.bold);
    font.setItalic(s.italic);
    font.setLetterSpacing(QFont::AbsoluteSpacing, s.letterSpacing);
    font.setHintingPreference(QFont::PreferNoHinting);
    const QFontMetricsF fm(font);
    const QStringList lines = text.split(QLatin1Char('\n'));
    const double lineStep = fm.height() * s.lineSpacing;
    const double blockHeight = fm.height() + lineStep * static_cast<double>(lines.size() - 1);

    double widest = 0;
    for (const QString& line : lines) {
        widest = std::max(widest, fm.horizontalAdvance(line));
    }
    QPainterPath path;
    double baseline = -blockHeight / 2.0 + fm.ascent();
    for (const QString& line : lines) {
        const double w = fm.horizontalAdvance(line);
        double x = -widest / 2.0; // left
        if (s.align == model::TextAlign::Center) {
            x = -w / 2.0;
        } else if (s.align == model::TextAlign::Right) {
            x = widest / 2.0 - w;
        }
        path.addText(QPointF(x, baseline), font, line);
        baseline += lineStep;
    }
    return path;
}

} // namespace

void blurAlpha(RgbaImage& image, int radius)
{
    if (radius <= 0 || image.empty()) {
        return;
    }
    const int w = image.width;
    const int h = image.height;
    std::vector<int> a(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (std::size_t i = 0; i < a.size(); ++i) {
        a[i] = image.pixels[i * 4 + 3];
    }
    std::vector<int> tmp(a.size());
    auto pass = [&](bool horizontal) {
        const int len = horizontal ? w : h;
        const int lines = horizontal ? h : w;
        for (int l = 0; l < lines; ++l) {
            auto at = [&](int i) -> int& {
                return horizontal ? a[static_cast<std::size_t>(l * w + i)] : a[static_cast<std::size_t>(i * w + l)];
            };
            auto out = [&](int i) -> int& {
                return horizontal ? tmp[static_cast<std::size_t>(l * w + i)] : tmp[static_cast<std::size_t>(i * w + l)];
            };
            int sum = 0;
            for (int i = -radius; i <= radius; ++i) {
                sum += at(std::clamp(i, 0, len - 1));
            }
            for (int i = 0; i < len; ++i) {
                out(i) = sum / (2 * radius + 1);
                sum += at(std::min(i + radius + 1, len - 1)) - at(std::max(i - radius, 0));
            }
        }
        a.swap(tmp);
    };
    for (int k = 0; k < 3; ++k) {
        pass(true);
        pass(false);
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        image.pixels[i * 4 + 3] = static_cast<std::uint8_t>(std::clamp(a[i], 0, 255));
    }
}

RgbaImage rasterizeText(const std::string& utf8Text, const model::TextStyle& s, double scaleX, double scaleY)
{
    const QString text = QString::fromUtf8(utf8Text.data(), static_cast<qsizetype>(utf8Text.size()));
    const QPainterPath path = textPath(text, s);
    if (path.isEmpty() || scaleX <= 0 || scaleY <= 0) {
        return RgbaImage(1, 1, 0, 0, 0, 0);
    }
    // Extents around the block centre (project pixels), symmetric so that the
    // image centre is the text centre.
    QRectF box = path.boundingRect();
    if (s.background) {
        box.adjust(-s.backgroundPadding, -s.backgroundPadding, s.backgroundPadding, s.backgroundPadding);
    }
    QRectF extent = box;
    if (s.outline) {
        extent.adjust(-s.outlineWidth, -s.outlineWidth, s.outlineWidth, s.outlineWidth);
    }
    if (s.shadow) {
        QRectF shadowBox = extent.translated(s.shadowOffsetX, s.shadowOffsetY);
        shadowBox.adjust(-s.shadowBlur * 2, -s.shadowBlur * 2, s.shadowBlur * 2, s.shadowBlur * 2);
        extent = extent.united(shadowBox);
    }
    const double halfW = std::max(std::abs(extent.left()), std::abs(extent.right())) + 2;
    const double halfH = std::max(std::abs(extent.top()), std::abs(extent.bottom())) + 2;
    const int w = std::clamp(static_cast<int>(std::ceil(2 * halfW * scaleX)), 1, 16384);
    const int h = std::clamp(static_cast<int>(std::ceil(2 * halfH * scaleY)), 1, 16384);

    auto paintBody = [&](QPainter& p, const QColor* only) {
        p.setRenderHint(QPainter::Antialiasing, true);
        p.translate(w / 2.0, h / 2.0);
        p.scale(scaleX, scaleY);
        if (s.background && !only) {
            p.setPen(Qt::NoPen);
            p.setBrush(argb(s.backgroundColor));
            const double r = std::min(box.height(), box.width()) * 0.12;
            p.drawRoundedRect(box, r, r);
        }
        if (s.outline && s.outlineWidth > 0) {
            // The stroke is centred on the outline: double width = visible width.
            p.setPen(QPen(only ? *only : argb(s.outlineColor), s.outlineWidth * 2, Qt::SolidLine, Qt::RoundCap,
                          Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
        p.setPen(Qt::NoPen);
        if (s.fill) {
            p.setBrush(only ? *only : argb(s.color));
            p.drawPath(path);
        } else {
            // 縁のみ: the letters themselves are cut out of the outline (and
            // the background), leaving a hollow ring around them.
            p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            p.setBrush(Qt::black);
            p.drawPath(path);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
    };

    QImage body(w, h, QImage::Format_ARGB32_Premultiplied);
    body.fill(Qt::transparent);
    {
        QPainter p(&body);
        paintBody(p, nullptr);
    }
    if (!s.shadow) {
        return toRgba(body);
    }

    // Shadow: the same shape in the shadow colour, offset and blurred, underneath.
    QImage shadowImg(w, h, QImage::Format_ARGB32_Premultiplied);
    shadowImg.fill(Qt::transparent);
    {
        QPainter p(&shadowImg);
        p.translate(s.shadowOffsetX * scaleX, s.shadowOffsetY * scaleY);
        const QColor solid = argb(s.shadowColor | 0xFF000000u);
        paintBody(p, &solid);
    }
    RgbaImage shadow = toRgba(shadowImg);
    blurAlpha(shadow, static_cast<int>(std::lround(s.shadowBlur * std::min(scaleX, scaleY) / 2.0)));
    const QColor sc = argb(s.shadowColor);
    for (std::size_t i = 0; i < shadow.pixels.size(); i += 4) {
        shadow.pixels[i] = static_cast<std::uint8_t>(sc.red());
        shadow.pixels[i + 1] = static_cast<std::uint8_t>(sc.green());
        shadow.pixels[i + 2] = static_cast<std::uint8_t>(sc.blue());
        shadow.pixels[i + 3] = static_cast<std::uint8_t>(shadow.pixels[i + 3] * sc.alpha() / 255);
    }
    QImage combined(reinterpret_cast<const uchar*>(shadow.pixels.data()), w, h, w * 4, QImage::Format_RGBA8888);
    QImage out = combined.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    {
        QPainter p(&out);
        p.drawImage(0, 0, body);
    }
    return toRgba(out);
}

RgbaImage rasterizePlaceholder(const std::string& utf8Name, bool analyzing, int width, int height)
{
    if (width <= 0 || height <= 0) {
        return {};
    }
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(0x2A, 0x2C, 0x31));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QString name = QString::fromUtf8(utf8Name.data(), static_cast<qsizetype>(utf8Name.size()));
    const QString status = analyzing ? QCoreApplication::translate("Preview", "解析中…")
                                     : QCoreApplication::translate("Preview", "⚠ リンク切れ");
    p.setPen(analyzing ? QColor(0x8C, 0x90, 0x99) : QColor(0xE8, 0xC0, 0x60));
    p.setFont(uiFont(std::max(10, height / 12), true));
    p.drawText(QRect(0, 0, width, height / 2 + height / 24), Qt::AlignHCenter | Qt::AlignBottom, status);
    p.setPen(QColor(0xDA, 0xDB, 0xDF));
    p.setFont(uiFont(std::max(9, height / 18), false));
    p.drawText(QRect(8, height / 2 + height / 16, width - 16, height / 2), Qt::AlignHCenter | Qt::AlignTop, name);
    p.end();
    return toRgba(img);
}

} // namespace destiny::ui
