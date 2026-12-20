#include "PreviewView.h"

#include "theme/Theme.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace destiny::ui {

namespace {

/// Shared by both implementations: background, letterboxed frame, border,
/// selection overlay.
void paintPreview(QPainter& p, const QSize& area, const QImage& image, const QSize& canvas,
                  const PreviewOverlay& overlay)
{
    const auto& c = darkColors();
    p.fillRect(QRect(QPoint(0, 0), area), c.base);
    const QSize source = canvas.isEmpty() ? image.size() : canvas;
    if (source.isEmpty()) {
        return;
    }
    const QRectF target = canvasTargetRect(area, source);
    if (image.isNull()) {
        p.fillRect(target, Qt::black);
    } else {
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(target, image);
    }
    p.setPen(c.border);
    p.drawRect(target.adjusted(-1, -1, 0, 0));

    if (!overlay.info.isEmpty()) {
        // A text strip at the top of the picture (camera mode).
        QFont f = p.font();
        f.setPointSizeF(f.pointSizeF() * 0.95);
        p.setFont(f);
        const QFontMetrics fm(f);
        const QString text = fm.elidedText(overlay.info, Qt::ElideRight, static_cast<int>(target.width()) - 16);
        const QRectF box(target.left() + 6, target.top() + 6, fm.horizontalAdvance(text) + 14, fm.height() + 8);
        p.fillRect(box, QColor(0, 0, 0, 170));
        p.setPen(QColor(235, 235, 235));
        p.drawText(box, Qt::AlignCenter, text);
    }
    if (overlay.outlines.empty() && overlay.lines.empty() && overlay.motionLines.empty() &&
        overlay.nullMarkers.empty()) {
        return;
    }
    const QTransform map = canvasToWidget(area, source);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setClipRect(target.adjusted(-12, -40, 12, 12));
    // Null objects: a dashed square with a cross.
    for (const QPolygonF& box : overlay.nullMarkers) {
        const QPolygonF w = map.map(box);
        if (w.size() != 4) {
            continue;
        }
        const QPointF centre = (w[0] + w[2]) / 2.0;
        p.setBrush(Qt::NoBrush);
        for (const auto& [color, width, style] :
             {std::tuple{QColor(0, 0, 0, 150), 3.0, Qt::SolidLine}, std::tuple{QColor(0xE0, 0x5A, 0x4E), 1.4, Qt::DashLine}}) {
            p.setPen(QPen(color, width, style));
            p.drawPolygon(w);
            p.drawLine(centre + (w[1] - w[0]) * 0.2, centre - (w[1] - w[0]) * 0.2);
            p.drawLine(centre + (w[3] - w[0]) * 0.2, centre - (w[3] - w[0]) * 0.2);
        }
    }
    // Motion path: under everything else; dots per frame show the speed,
    // diamonds are the keyframes (drag them to move the point).
    const QColor pathColor(0xF2, 0xC1, 0x4E);
    for (const QPolygonF& line : overlay.motionLines) {
        const QPolygonF w = map.map(line);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 140), 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(w);
        p.setPen(QPen(pathColor, 1.5, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(w);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(pathColor);
    for (const QPointF& dot : overlay.motionDots) {
        p.drawEllipse(map.map(dot), 1.6, 1.6);
    }
    for (std::size_t i = 0; i < overlay.motionKeys.size(); ++i) {
        const QPointF w = map.map(overlay.motionKeys[i]);
        const bool hot = static_cast<int>(i) == overlay.motionKeyHighlighted;
        const double r = hot ? 7.5 : 6.0;
        QPolygonF diamond;
        diamond << w + QPointF(0, -r) << w + QPointF(r, 0) << w + QPointF(0, r) << w + QPointF(-r, 0);
        p.setPen(QPen(QColor(0, 0, 0, 170), 1.5));
        p.setBrush(hot ? pathColor.lighter(130) : pathColor);
        p.drawPolygon(diamond);
    }
    // 3D gizmo: under the outlines, each line with a dark edge.
    for (const auto& line : overlay.lines) {
        const QPolygonF w = map.map(line.points);
        const double width = line.highlighted ? 3.5 : 2.2;
        for (const auto& [pen, wid] : {std::pair{QColor(0, 0, 0, 150), width + 2.0},
                                      std::pair{line.highlighted ? line.color.lighter(140) : line.color, width}}) {
            p.setPen(QPen(pen, wid, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            if (line.closed) {
                p.drawPolygon(w);
            } else {
                p.drawPolyline(w);
            }
        }
        if (w.size() >= 2 && (line.arrowHead || line.squareHead)) {
            const QPointF end = w.back();
            const QPointF dir = end - w[w.size() - 2];
            const double len = std::hypot(dir.x(), dir.y());
            p.setPen(QPen(QColor(0, 0, 0, 150), 1.5));
            p.setBrush(line.highlighted ? line.color.lighter(140) : line.color);
            if (line.squareHead) {
                p.drawRect(QRectF(end - QPointF(5, 5), QSizeF(10, 10)));
            } else if (len > 0) {
                const QPointF u = dir / len;
                const QPointF n(-u.y(), u.x());
                QPolygonF head;
                head << end + u * 9.0 << end + n * 5.0 << end - n * 5.0;
                p.drawPolygon(head);
            }
        }
    }
    if (overlay.outlines.empty()) {
        return;
    }
    p.setBrush(Qt::NoBrush);
    for (const QPolygonF& poly : overlay.outlines) {
        p.setPen(QPen(QColor(0, 0, 0, 140), 3));
        p.drawPolygon(map.map(poly));
        p.setPen(QPen(c.accent, 1.5));
        p.drawPolygon(map.map(poly));
    }
    if (overlay.handles && overlay.outlines.front().size() == 4) {
        const QPolygonF poly = map.map(overlay.outlines.front());
        const QPointF topMid = (poly[0] + poly[1]) / 2.0;
        const QPointF rot = map.map(overlay.rotateHandle);
        p.setPen(QPen(c.accent, 1.2));
        p.drawLine(topMid, rot);
        p.setBrush(c.base);
        p.drawEllipse(rot, 5.5, 5.5);
        for (const QPointF& corner : poly) {
            p.drawRect(QRectF(corner - QPointF(4.5, 4.5), QSizeF(9, 9)));
        }
    }
    // Effect points: a ring with a cross, visible on light and dark pictures.
    for (const QPointF& point : overlay.points) {
        const QPointF w = map.map(point);
        for (const auto& [pen, width] : {std::pair{QColor(0, 0, 0, 150), 3.5}, std::pair{c.accent, 1.5}}) {
            p.setPen(QPen(pen, width));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(w, 7.0, 7.0);
            p.drawLine(w - QPointF(12, 0), w - QPointF(3, 0));
            p.drawLine(w + QPointF(3, 0), w + QPointF(12, 0));
            p.drawLine(w - QPointF(0, 12), w - QPointF(0, 3));
            p.drawLine(w + QPointF(0, 3), w + QPointF(0, 12));
        }
    }
}

class RasterPreviewView final : public QWidget, public PreviewView {
public:
    explicit RasterPreviewView(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("PreviewView"));
        setMinimumSize(160, 90);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }
    void setFrame(const QImage& image) override
    {
        m_image = image;
        update();
    }
    void setCanvasSize(const QSize& size) override
    {
        m_canvas = size;
        update();
    }
    void setOverlay(const PreviewOverlay& overlay) override
    {
        m_overlay = overlay;
        update();
    }
    QSize canvasSize() const override { return m_canvas; }
    QWidget* widget() override { return this; }
    bool isHardwareAccelerated() const override { return false; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        paintPreview(p, size(), m_image, m_canvas, m_overlay);
    }

private:
    QImage m_image;
    QSize m_canvas{16, 9};
    PreviewOverlay m_overlay;
};

/// QPainter on a QOpenGLWidget uses Qt's OpenGL paint engine: the frame is
/// uploaded as a texture and scaled by the GPU.
class GlPreviewView final : public QOpenGLWidget, public PreviewView {
public:
    explicit GlPreviewView(QWidget* parent) : QOpenGLWidget(parent)
    {
        setObjectName(QStringLiteral("PreviewView"));
        setMinimumSize(160, 90);
    }
    void setFrame(const QImage& image) override
    {
        m_image = image;
        update();
    }
    void setCanvasSize(const QSize& size) override
    {
        m_canvas = size;
        update();
    }
    void setOverlay(const PreviewOverlay& overlay) override
    {
        m_overlay = overlay;
        update();
    }
    QSize canvasSize() const override { return m_canvas; }
    QWidget* widget() override { return this; }
    bool isHardwareAccelerated() const override { return true; }

protected:
    void paintGL() override
    {
        QPainter p(this);
        paintPreview(p, size(), m_image, m_canvas, m_overlay);
    }

private:
    QImage m_image;
    QSize m_canvas{16, 9};
    PreviewOverlay m_overlay;
};

} // namespace

QRectF canvasTargetRect(const QSize& area, const QSize& canvas)
{
    if (canvas.isEmpty()) {
        return {};
    }
    const double margin = 8;
    const double scale = std::min((area.width() - 2 * margin) / canvas.width(),
                                  (area.height() - 2 * margin) / canvas.height());
    const double w = std::max(1.0, canvas.width() * scale);
    const double h = std::max(1.0, canvas.height() * scale);
    return {std::round((area.width() - w) / 2.0), std::round((area.height() - h) / 2.0), std::round(w), std::round(h)};
}

QTransform canvasToWidget(const QSize& area, const QSize& canvas)
{
    const QRectF r = canvasTargetRect(area, canvas);
    if (r.isEmpty()) {
        return {};
    }
    QTransform t;
    t.translate(r.left(), r.top());
    t.scale(r.width() / canvas.width(), r.height() / canvas.height());
    return t;
}

bool openGLAvailable()
{
    static const bool available = [] {
        if (qEnvironmentVariable("DESTINY_PREVIEW") == QStringLiteral("raster")) {
            return false;
        }
        QOpenGLContext ctx;
        if (!ctx.create()) {
            return false;
        }
        QOffscreenSurface surface;
        surface.create();
        return surface.isValid() && ctx.makeCurrent(&surface);
    }();
    return available;
}

PreviewView* createPreviewView(QWidget* parent)
{
    if (openGLAvailable()) {
        return new GlPreviewView(parent);
    }
    return new RasterPreviewView(parent);
}

} // namespace destiny::ui
