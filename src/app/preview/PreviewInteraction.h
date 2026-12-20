#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include "MotionPath.h"
#include "Preview3DTools.h"

#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include <array>
#include <optional>
#include <string>
#include <vector>

class QMouseEvent;

namespace destiny::ui {

class AppSession;
class PreviewPresenter;
class PreviewView;
struct LayerBox;

/// Direct manipulation of objects on the preview (AviUtl-style):
///   click            select the topmost object under the cursor
///   drag             move (Shift: horizontal or vertical only)
///   drag a corner    scale around the centre, keeping the aspect ratio
///                    (Shift: free aspect)
///   drag the knob    rotate (Shift: 15° steps)
///   drag a ⊕ point   move an effect point (e.g. the centre of a radial blur)
/// Extended (3D) objects show their projected outline and can be moved
/// along the screen (scaled by their depth). The selected one also shows the
/// 3D gizmo (move / rotate / scale along X, Y, Z; Shift: uniform scale,
/// 15° steps). Camera operation mode (Preview3DTools) takes over all mouse
/// input of the preview while on: drag turns, Shift+drag moves, the wheel
/// zooms (Ctrl: forward/back), Esc leaves the mode.
/// Every drag is a single undo step. Geometry comes from what was actually
/// rendered (PreviewPresenter::currentBoxes), so text works too.
class PreviewInteraction final : public QObject {
    Q_OBJECT

public:
    PreviewInteraction(AppSession& session, PreviewPresenter& presenter, PreviewView& view);

    enum class Hit { None, Body, Corner, Rotate, EffectPoint, Gizmo, Camera, PathKey };

    // 3D tools (the preview panel's buttons).
    void setCameraMode(bool on);
    [[nodiscard]] bool cameraMode() const noexcept { return m_tools.cameraMode(); }
    void setGizmoVisible(bool on);
    [[nodiscard]] bool gizmoVisible() const noexcept { return m_tools.gizmoVisible(); }
    void setGizmoMode(GizmoMode mode);
    [[nodiscard]] GizmoMode gizmoMode() const noexcept { return m_tools.gizmoMode(); }
    bool resetCamera();
    /// Wheel steps at the preview (camera mode: zoom, Ctrl: forward/back).
    bool wheel(double steps, Qt::KeyboardModifiers mods);
    /// The gizmo shown for the selected object (canvas pixels).
    [[nodiscard]] std::optional<GizmoGeometry> currentGizmo() const;
    /// The motion path (移動経路) of the selected object, when it moves.
    [[nodiscard]] std::optional<MotionPath> currentMotionPath() const;

    /// A point parameter of an effect of the selected object, shown on the preview.
    struct EffectPoint {
        Uuid clip;
        Uuid effect;
        std::string key;  ///< parameter key (values "<key>.x" / "<key>.y")
        QPointF canvas;   ///< where it is drawn, canvas pixels
        double scaleX = 1; ///< canvas pixels per value unit (object scale x preview scale)
        double scaleY = 1;
        double rotation = 0;
        QPointF origin;   ///< canvas position of value (0, 0): the object's centre
        double min = 0;
        double max = 0;
    };
    /// Points of the topmost selected object at the current frame.
    [[nodiscard]] std::vector<EffectPoint> effectPoints() const;

    // Exposed for tests: the same entry points the event filter uses
    // (positions in widget pixels).
    bool press(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void move(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void release();
    [[nodiscard]] Hit hitTest(const QPointF& widgetPos, std::optional<Uuid>* clip = nullptr) const;

    /// Rotated box of a layer in canvas pixels (top-left, top-right, bottom-right, bottom-left).
    [[nodiscard]] static QPolygonF outline(const LayerBox& box);

signals:
    void cameraModeChanged(bool on);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateOverlay();
    [[nodiscard]] const LayerBox* selectedBox() const;
    [[nodiscard]] QPointF toCanvas(const QPointF& widgetPos) const;
    [[nodiscard]] double widgetPixelsPerCanvasPixel() const;
    void apply(const model::Transform& t);
    void moveEffectPoint(const QPointF& canvasPos);
    void updateCursor(const QPointF& widgetPos);

    AppSession& m_session;
    PreviewPresenter& m_presenter;
    PreviewView& m_view;
    Preview3DTools m_tools;
    std::optional<GizmoAxis> m_gizmoHover;
    int m_pathHover = -1; ///< motion path keyframe under the mouse
    std::optional<LayerBox> m_pathBox; ///< the object as drawn when a path point was grabbed
    model::Transform m_pathNow;         ///< its placement at the playhead then

    Hit m_gesture = Hit::None;
    std::optional<Uuid> m_clip;
    std::optional<EffectPoint> m_point; ///< point being dragged
    model::Transform m_start;
    model::Transform m_parent; ///< the grabbed object's parent placement (identity: none)
    std::int64_t m_localFrame = 0; ///< clip frame the gesture edits (keyframes)
    QPointF m_pressCanvas;
    QPointF m_center;     ///< object centre in canvas pixels at press
    QPointF m_halfSize;   ///< unrotated half size in canvas pixels at press
    double m_rotation = 0;
    double m_depthScale = 1; ///< screen size per object size at the grabbed object's depth (3D)
    std::array<double, 3> m_screenRight{1, 0, 0}; ///< world direction of screen right (3D)
    std::array<double, 3> m_screenDown{0, 1, 0};
    int m_gestureSerial = 0;
    bool m_changed = false;
};

} // namespace destiny::ui
