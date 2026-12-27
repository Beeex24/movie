#pragma once

#include <QImage>
#include <QPolygonF>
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
    std::vector<QPolygonF> outlines; ///< one rotated box per selected object
    bool handles = false;            ///< draw scale/rotate handles on outlines[0]
    QPointF rotateHandle;            ///< canvas position of the rotate handle

    /// Motion path of the selected object (After Effects-style): where its
    /// centre is on every frame of the clip, and its position keyframes.
    enum class PathKeyKind { Start, Middle, End };
    struct PathKey {
        QPointF pos;
        PathKeyKind kind = PathKeyKind::Middle;
        bool current = false; ///< the playhead is on this keyframe
    };
    QPolygonF motionPath;          ///< canvas pixels, one point per (sampled) frame
    std::vector<QPointF> frameDots; ///< spacing shows the speed (closer = slower)
    std::vector<PathKey> pathKeys;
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
