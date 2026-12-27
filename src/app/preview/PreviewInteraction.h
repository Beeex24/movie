#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include <optional>
#include <vector>

class QMenu;
class QMouseEvent;

namespace destiny::ui {

class AppSession;
class PreviewPresenter;
class PreviewView;
struct LayerBox;
struct PreviewOverlay;

/// Direct manipulation of objects on the preview (AviUtl-style):
///   click            select the topmost object under the cursor
///   drag             move (Shift: horizontal or vertical only)
///   drag a corner    scale around the centre, keeping the aspect ratio
///                    (Shift: free aspect)
///   drag the knob    rotate (Shift: 15° steps)
///   motion path      when the position is animated, the path and its
///                    keyframes are drawn (green = start, red = end).
///                    Drag a keyframe point to move that point (Shift: one
///                    axis), click it to jump there, right-click it for the
///                    curve / removal. Dragging the object elsewhere on the
///                    timeline adds a point there (After Effects / AviUtl).
/// Every drag is a single undo step. Geometry comes from what was actually
/// rendered (PreviewPresenter::currentBoxes), so text works too.
class PreviewInteraction final : public QObject {
    Q_OBJECT

public:
    PreviewInteraction(AppSession& session, PreviewPresenter& presenter, PreviewView& view);

    enum class Hit { None, Body, Corner, Rotate, PathKey };

    // Exposed for tests: the same entry points the event filter uses
    // (positions in widget pixels).
    bool press(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void move(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void release();
    /// `keyFrame` receives the clip frame of a hit position keyframe (Hit::PathKey).
    [[nodiscard]] Hit hitTest(const QPointF& widgetPos, std::optional<Uuid>* clip = nullptr,
                              std::int64_t* keyFrame = nullptr) const;
    /// Builds the right-click menu of a motion path keyframe (also used by tests).
    /// Returns false when there is no keyframe point under `widgetPos`.
    bool populatePathKeyMenu(QMenu& menu, const QPointF& widgetPos);

    /// Rotated box of a layer in canvas pixels (top-left, top-right, bottom-right, bottom-left).
    [[nodiscard]] static QPolygonF outline(const LayerBox& box);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateOverlay();
    [[nodiscard]] const LayerBox* selectedBox() const;
    [[nodiscard]] QPointF toCanvas(const QPointF& widgetPos) const;
    [[nodiscard]] double widgetPixelsPerCanvasPixel() const;
    void apply(const model::Transform& t);
    void updateCursor(const QPointF& widgetPos);
    /// Motion path and keyframe points of `box`'s clip (empty if not animated).
    void buildMotionPath(const LayerBox& box, PreviewOverlay& out);

    AppSession& m_session;
    PreviewPresenter& m_presenter;
    PreviewView& m_view;

    Hit m_gesture = Hit::None;
    std::optional<Uuid> m_clip;
    model::Transform m_start;
    std::int64_t m_localFrame = 0; ///< clip frame the gesture edits (keyframes)
    QPointF m_pressCanvas;
    QPointF m_center;     ///< object centre in canvas pixels at press
    QPointF m_halfSize;   ///< unrotated half size in canvas pixels at press
    double m_rotation = 0;
    int m_gestureSerial = 0;
    bool m_changed = false;
    /// Position keyframes shown on the preview: clip frame and canvas position.
    struct PathPoint {
        std::int64_t frame = 0;
        QPointF pos;
    };
    Uuid m_pathClip;
    std::vector<PathPoint> m_pathPoints;
};

} // namespace destiny::ui
