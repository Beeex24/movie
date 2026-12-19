#include "Preview3DTools.h"

#include "AppSession.h"
#include "CameraNavigation.h"
#include "FrameRenderer.h"
#include "PreviewPresenter.h"
#include "keyframes/KeyframeButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/CameraTargets.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Space3D.h"

#include <algorithm>
#include <cmath>

namespace destiny::ui {

Preview3DTools::Preview3DTools(AppSession& session, PreviewPresenter& presenter)
    : m_session(session), m_presenter(presenter)
{
}

model::CameraSettings Preview3DTools::settingsNow(const model::Clip& camera) const
{
    return model::cameraSettingsAt(camera,
                                   static_cast<double>(clipLocalFrame(camera, m_session.timelineController().playhead())));
}

const model::Clip* Preview3DTools::cameraClip() const
{
    const auto a = model::cameraAt(m_session.timeline(), m_session.timelineController().playhead());
    return a.camera ? m_session.timeline().findClip(*a.camera) : nullptr;
}

std::optional<GizmoGeometry> Preview3DTools::gizmoFor(const LayerBox* selected, double size) const
{
    if (!m_gizmoVisible || m_cameraMode || !selected || !selected->projected || !selected->placement) {
        return std::nullopt;
    }
    const model::Clip* c = m_session.timeline().findClip(selected->clip);
    if (!c) {
        return std::nullopt;
    }
    const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());
    return buildGizmo(m_gizmoMode, *selected->placement, model::transformAt(*c, static_cast<double>(local)), size);
}

bool Preview3DTools::applyCamera(const QString& label, const model::CameraSettings& settings,
                                 const std::string& mergeKey)
{
    if (!m_target) {
        return false;
    }
    const Uuid id = *m_target;
    const model::Clip* c = m_session.timeline().findClip(id);
    if (!c) {
        return false;
    }
    // Animated values get a keyframe at the playhead (like the properties).
    const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());
    return m_session
        .editTimeline(
            label, [&](model::Timeline& tl) { return model::edit::applyCameraAt(tl, id, local, settings); }, mergeKey)
        .ok;
}

bool Preview3DTools::pressCamera(const QPointF& widgetPos, Qt::KeyboardModifiers mods)
{
    const model::Clip* cam = cameraClip();
    if (!cam) {
        emit m_session.statusMessage(
            QObject::tr("この時刻にカメラ制御がありません（タイムラインの右クリック「カメラ制御を追加」）"), 4000);
        return false;
    }
    if (const auto loc = m_session.timeline().locate(cam->id); loc && m_session.timeline().tracks[loc->track].locked) {
        emit m_session.statusMessage(QObject::tr("カメラのトラックはロックされています"), 3000);
        return false;
    }
    m_target = cam->id;
    m_cameraStart = settingsNow(*cam);
    m_pressWidget = widgetPos;
    m_drag = mods.testFlag(Qt::ShiftModifier) ? Drag::CameraPan : Drag::CameraTurn;
    ++m_serial;
    return true;
}

void Preview3DTools::moveCamera(const QPointF& widgetPos, double canvasPerWidget)
{
    if (m_drag != Drag::CameraTurn && m_drag != Drag::CameraPan) {
        return;
    }
    const QPointF d = widgetPos - m_pressWidget;
    const model::CameraSettings next =
        m_drag == Drag::CameraTurn
            ? turnCamera(m_cameraStart, d.x(), d.y())
            : panCamera(m_cameraStart, d.x() * canvasPerWidget, d.y() * canvasPerWidget, m_presenter.canvasScale());
    applyCamera(m_drag == Drag::CameraTurn ? QObject::tr("カメラの回転") : QObject::tr("カメラの移動"), next,
                "camera-gesture:" + std::to_string(m_serial));
}

void Preview3DTools::wheelCamera(double steps, Qt::KeyboardModifiers mods)
{
    const model::Clip* cam = cameraClip();
    if (!cam || steps == 0.0) {
        return;
    }
    if (const auto loc = m_session.timeline().locate(cam->id); loc && m_session.timeline().tracks[loc->track].locked) {
        return;
    }
    // Steps less than a moment apart are one undo step.
    if (!m_lastWheel.isValid() || m_lastWheel.elapsed() > 700) {
        ++m_wheelSerial;
    }
    m_lastWheel.restart();
    m_target = cam->id;
    const bool dolly = mods.testFlag(Qt::ControlModifier);
    const model::CameraSettings now = settingsNow(*cam);
    const model::CameraSettings next = dolly ? dollyCamera(now, steps) : zoomCamera(now, steps);
    applyCamera(dolly ? QObject::tr("カメラの前後移動") : QObject::tr("カメラのズーム"), next,
                "camera-wheel:" + cam->id.toString() + ":" + std::to_string(m_wheelSerial));
    m_target.reset();
}

bool Preview3DTools::resetCamera()
{
    const model::Clip* cam = cameraClip();
    if (!cam) {
        emit m_session.statusMessage(QObject::tr("この時刻にカメラ制御がありません"), 3000);
        return false;
    }
    m_target = cam->id;
    const bool ok = applyCamera(QObject::tr("カメラのリセット"), ui::resetCamera(settingsNow(*cam)), {});
    m_target.reset();
    return ok;
}

void Preview3DTools::pressGizmo(const Uuid& clip, GizmoAxis axis, const GizmoGeometry& g, const QPointF& canvasPos)
{
    const model::Clip* c = m_session.timeline().findClip(clip);
    if (!c) {
        return;
    }
    m_target = clip;
    m_axis = axis;
    m_gizmo = g;
    m_pressCanvas = canvasPos;
    m_localFrame = clipLocalFrame(*c, m_session.timelineController().playhead());
    m_transformStart = model::transformAt(*c, static_cast<double>(m_localFrame));
    m_drag = Drag::Gizmo;
    ++m_serial;
}

void Preview3DTools::moveGizmo(const QPointF& canvasPos, bool uniform)
{
    if (m_drag != Drag::Gizmo || !m_target) {
        return;
    }
    const model::Transform t =
        dragGizmo(m_gizmo, m_axis, m_transformStart, m_pressCanvas, canvasPos, m_presenter.canvasScale(), uniform);
    const QString label = m_gizmo.mode == GizmoMode::Move     ? QObject::tr("3D の移動")
                          : m_gizmo.mode == GizmoMode::Rotate ? QObject::tr("3D の回転")
                                                              : QObject::tr("3D の拡大縮小");
    const Uuid id = *m_target;
    const std::int64_t frame = m_localFrame;
    m_session.editTimeline(
        label, [&](model::Timeline& tl) { return model::edit::applyTransformAt(tl, id, frame, t); },
        "gizmo-gesture:" + std::to_string(m_serial));
}

void Preview3DTools::release()
{
    m_drag = Drag::None;
    m_target.reset();
}

QString Preview3DTools::cameraInfo() const
{
    const model::Clip* cam = cameraClip();
    if (!cam) {
        return QObject::tr("カメラ操作：この時刻にカメラ制御がありません");
    }
    const model::CameraSettings c = settingsNow(*cam);
    const auto a = model::cameraAt(m_session.timeline(), m_session.timelineController().playhead());
    const double fov = render::fieldOfViewForFocal(c.focalLength * c.zoom, std::max(1, m_session.project().settings.width));
    auto n = [](double v) { return QString::number(v, 'f', std::abs(v - std::round(v)) < 1e-9 ? 0 : 1); };
    QString angles = c.useTarget ? QObject::tr("注視点 %1, %2, %3  傾き %4°").arg(n(c.targetX), n(c.targetY), n(c.targetZ), n(c.rotationZ))
                                 : QObject::tr("回転 X %1°  Y %2°  Z %3°").arg(n(c.rotationX), n(c.rotationY), n(c.rotationZ));
    return QObject::tr("カメラ（レイヤー %1）  位置 %2, %3, %4  %5  ズーム %6%  視野角 %7°")
        .arg(a.cameraLayer)
        .arg(n(c.x), n(c.y), n(c.z), angles, n(c.zoom * 100.0), QString::number(fov, 'f', 1));
}

} // namespace destiny::ui
