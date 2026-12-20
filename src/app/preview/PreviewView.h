#pragma once

#include <QImage>
#include <QColor>
#include <QPolygonF>
#include <QString>
#include <QSize>
#include <QTransform>

#include <vector>

class QWidget;

namespace destiny::ui {

/// Displays rendered preview frames, scaled to fit with the project's aspect
/// ratio. Two implementations share the painting code:
///   - OpenGL (QOpenGLWidget): scaling and drawing on the GPU — the default
///   - raster (QWidget): fallback when no OpenGL context can be created, or
///     when DESTINY_PREVIEW=raster is set (driver problems, remote desktop)
/// Selection frames drawn over the picture, in canvas pixels.
struct PreviewOverlay {
    /// A coloured line in canvas pixels (3D gizmo arrows and rings).
    struct Line {
        QPolygonF points;
        QColor color;
        bool closed = false;
        bool highlighted = false; ///< under the mouse / being dragged
        bool arrowHead = false;   ///< move: arrow at the end; scale: square at the end
        bool squareHead = false;
    };
    std::vector<QPolygonF> outlines; ///< one rotated box per selected object
    std::vector<Line> lines;
    QString info; ///< a line of text shown at the top of the picture (camera mode)
    bool handles = false;            ///< draw scale/rotate handles on outlines[0]
    QPointF rotateHandle;            ///< canvas position of the rotate handle
    std::vector<QPointF> points;     ///< effect points that can be dragged (e.g. a blur centre)
    /// Path of the selected object's position (移動経路), canvas pixels.
    std::vector<QPolygonF> motionLines;
    std::vector<QPointF> motionDots; ///< one per frame
    std::vector<QPointF> motionKeys; ///< keyframes (can be dragged)
    int motionKeyHighlighted = -1;   ///< index in motionKeys under the mouse / dragged
    /// Null objects (always shown: they draw nothing themselves).
    std::vector<QPolygonF> nullMarkers;
};

/// Geometry shared by painting and interaction: where the canvas is drawn
/// inside a widget of `area` size.
[[nodiscard]] QRectF canvasTargetRect(const QSize& area, const QSize& canvas);
/// Maps canvas pixels to widget pixels.
[[nodiscard]] QTransform canvasToWidget(const QSize& area, const QSize& canvas);

class PreviewView {
public:
    virtual ~PreviewView() = default;
    virtual void setFrame(const QImage& image) = 0;
    /// Aspect ratio of the empty frame shown before the first image arrives.
    virtual void setCanvasSize(const QSize& size) = 0;
    virtual void setOverlay(const PreviewOverlay& overlay) = 0;
    [[nodiscard]] virtual QSize canvasSize() const = 0;
    [[nodiscard]] virtual QWidget* widget() = 0;
    [[nodiscard]] virtual bool isHardwareAccelerated() const = 0;
};

/// Creates the best available implementation.
[[nodiscard]] PreviewView* createPreviewView(QWidget* parent);

/// True if an OpenGL context can be created on this machine (cached).
[[nodiscard]] bool openGLAvailable();

} // namespace destiny::ui
