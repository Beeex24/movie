#pragma once

#include "Gizmo.h"

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QElapsedTimer>
#include <QPointF>
#include <QString>

#include <optional>
#include <string>

namespace destiny::ui {

class AppSession;
class PreviewPresenter;
struct LayerBox;
struct PreviewOverlay;

/// The 3D tools of the preview, driven by PreviewInteraction:
///   - camera operation mode (カメラ操作モード): while on, every drag and
///     wheel step operates the camera in charge at the playhead
///     (CameraNavigation) instead of objects, so the two never compete;
///   - the 3D gizmo of the selected extended object (Gizmo).
/// Every drag and every run of wheel steps is one undo step.
class Preview3DTools {
public:
    Preview3DTools(AppSession& session, PreviewPresenter& presenter);

    void setCameraMode(bool on) { m_cameraMode = on; }
    [[nodiscard]] bool cameraMode() const noexcept { return m_cameraMode; }
    void setGizmoVisible(bool on) { m_gizmoVisible = on; }
    [[nodiscard]] bool gizmoVisible() const noexcept { return m_gizmoVisible; }
    void setGizmoMode(GizmoMode mode) { m_gizmoMode = mode; }
    [[nodiscard]] GizmoMode gizmoMode() const noexcept { return m_gizmoMode; }

    /// Gizmo of `selected` (an extended object's box) with handles of
    /// `size` canvas pixels; nullopt when hidden or not applicable.
    [[nodiscard]] std::optional<GizmoGeometry> gizmoFor(const LayerBox* selected, double size) const;

    /// Camera operation. `canvasPerWidget`: canvas pixels per widget pixel.
    /// press: false when there is no usable camera (a message is shown).
    bool pressCamera(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void moveCamera(const QPointF& widgetPos, double canvasPerWidget);
    /// Wheel: `steps` (positive = away from the user = closer/forward).
    void wheelCamera(double steps, Qt::KeyboardModifiers mods);
    /// The default camera for the camera in charge (keeps its target layers).
    bool resetCamera();

    /// Gizmo drag of `axis` of the gizmo `g` of `clip` (geometry at the press).
    void pressGizmo(const Uuid& clip, GizmoAxis axis, const GizmoGeometry& g, const QPointF& canvasPos);
    void moveGizmo(const QPointF& canvasPos, bool uniform);

    void release();
    [[nodiscard]] bool dragging() const noexcept { return m_drag != Drag::None; }

    /// One line about the camera in charge at the playhead (position,
    /// angles, zoom, angle of view), or why there is none.
    [[nodiscard]] QString cameraInfo() const;

private:
    enum class Drag { None, CameraTurn, CameraPan, Gizmo };
    [[nodiscard]] const model::Clip* cameraClip() const;
    /// The camera's values at the playhead (keyframes evaluated).
    [[nodiscard]] model::CameraSettings settingsNow(const model::Clip& camera) const;
    bool applyCamera(const QString& label, const model::CameraSettings& settings, const std::string& mergeKey);

    AppSession& m_session;
    PreviewPresenter& m_presenter;
    bool m_cameraMode = false;
    bool m_gizmoVisible = true;
    GizmoMode m_gizmoMode = GizmoMode::Move;

    Drag m_drag = Drag::None;
    int m_serial = 0;
    QPointF m_pressWidget;
    QPointF m_pressCanvas;
    std::optional<Uuid> m_target; ///< camera or object being changed
    model::CameraSettings m_cameraStart;
    model::Transform m_transformStart;
    std::int64_t m_localFrame = 0;
    GizmoAxis m_axis = GizmoAxis::X;
    GizmoGeometry m_gizmo;
    QElapsedTimer m_lastWheel;
    int m_wheelSerial = 0;
};

} // namespace destiny::ui
