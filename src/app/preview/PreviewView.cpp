#include "PreviewView.h"

#include "theme/Theme.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <cmath>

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

    if (overlay.outlines.empty() && overlay.pathKeys.empty()) {
        return;
    }
    const QTransform map = canvasToWidget(area, source);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setClipRect(target.adjusted(-12, -40, 12, 12));

    // Motion path under the selection frame: dashed line, a dot per frame
    // (their spacing shows the speed), keyframes as squares —
    // green = start, red = end (AviUtl's colours), accent = in between.
    if (overlay.motionPath.size() > 1) {
        const QPolygonF path = map.map(overlay.motionPath);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 150), 3.0));
        p.drawPolyline(path);
        QPen dashed(c.accent, 1.4, Qt::DashLine);
        dashed.setDashPattern({4.0, 3.0});
        p.setPen(dashed);
        p.drawPolyline(path);
    }
    if (!overlay.frameDots.empty()) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 170));
        for (const QPointF& d : overlay.frameDots) {
            p.drawEllipse(map.map(d), 1.4, 1.4);
        }
    }
    for (const auto& k : overlay.pathKeys) {
        QColor fill = c.accent;
        if (k.kind == PreviewOverlay::PathKeyKind::Start) {
            fill = QColor(76, 200, 120);
        } else if (k.kind == PreviewOverlay::PathKeyKind::End) {
            fill = QColor(236, 84, 84);
        }
        const double half = k.current ? 6.0 : 4.5;
        const QPointF at = map.map(k.pos);
        p.setPen(QPen(QColor(0, 0, 0, 170), 1.2));
        p.setBrush(k.current ? fill : c.base);
        p.drawRect(QRectF(at - QPointF(half, half), QSizeF(2 * half, 2 * half)));
        if (!k.current) {
            p.setPen(QPen(fill, 2.0));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(at - QPointF(half - 1, half - 1), QSizeF(2 * half - 2, 2 * half - 2)));
        }
    }
    if (overlay.outlines.empty()) {
        return;
    }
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
