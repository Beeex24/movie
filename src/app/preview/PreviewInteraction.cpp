#include "PreviewInteraction.h"

#include "destiny/model/Animate.h"

#include "AppSession.h"
#include "PreviewPresenter.h"
#include "PreviewRenderer.h"
#include "PreviewView.h"
#include "timeline/TimelineController.h"

#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Placement.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHandleRadius = 9.0;      // widget pixels
constexpr double kRotateDistance = 28.0;   // widget pixels above the top edge

QPointF rotated(const QPointF& v, double degrees)
{
    const double r = degrees * kPi / 180.0;
    return {v.x() * std::cos(r) - v.y() * std::sin(r), v.x() * std::sin(r) + v.y() * std::cos(r)};
}

double length(const QPointF& v)
{
    return std::hypot(v.x(), v.y());
}

} // namespace

PreviewInteraction::PreviewInteraction(AppSession& session, PreviewPresenter& presenter, PreviewView& view)
    : QObject(view.widget()), m_session(session), m_presenter(presenter), m_view(view), m_tools(session, presenter)
{
    view.widget()->installEventFilter(this);
    view.widget()->setMouseTracking(true);
    connect(&presenter, &PreviewPresenter::frameShown, this, &PreviewInteraction::updateOverlay);
    connect(&session.timelineController(), &TimelineController::selectionChanged, this,
            &PreviewInteraction::updateOverlay);
}

QPolygonF PreviewInteraction::outline(const LayerBox& b)
{
    if (b.projected) {
        QPolygonF poly;
        for (int i = 0; i < 4; ++i) {
            poly << QPointF(b.quad[static_cast<std::size_t>(i * 2)], b.quad[static_cast<std::size_t>(i * 2 + 1)]);
        }
        return poly;
    }
    const QPointF c(b.centerX, b.centerY);
    const double hw = b.width / 2.0;
    const double hh = b.height / 2.0;
    QPolygonF poly;
    for (const QPointF& corner : {QPointF(-hw, -hh), QPointF(hw, -hh), QPointF(hw, hh), QPointF(-hw, hh)}) {
        poly << c + rotated(corner, b.rotation);
    }
    return poly;
}

const LayerBox* PreviewInteraction::selectedBox() const
{
    const auto& tc = m_session.timelineController();
    // Topmost selected object that is visible in this frame.
    const auto& boxes = m_presenter.currentBoxes();
    for (auto it = boxes.rbegin(); it != boxes.rend(); ++it) {
        if (tc.isSelected(it->clip)) {
            return &*it;
        }
    }
    return nullptr;
}

double PreviewInteraction::widgetPixelsPerCanvasPixel() const
{
    const QSize canvas = m_view.canvasSize();
    const QRectF r = canvasTargetRect(m_view.widget()->size(), canvas);
    return canvas.width() > 0 ? r.width() / canvas.width() : 1.0;
}

QPointF PreviewInteraction::toCanvas(const QPointF& widgetPos) const
{
    return canvasToWidget(m_view.widget()->size(), m_view.canvasSize()).inverted().map(widgetPos);
}

std::vector<PreviewInteraction::EffectPoint> PreviewInteraction::effectPoints() const
{
    std::vector<EffectPoint> out;
    const LayerBox* b = selectedBox();
    const model::Clip* clip = b ? m_session.timeline().findClip(b->clip) : nullptr;
    if (!clip || b->projected) {
        return out; // points of extended (3D) objects are edited in the properties only
    }
    const double local = static_cast<double>(std::clamp<std::int64_t>(
        m_session.timelineController().playhead() - clip->start, 0, std::max<std::int64_t>(0, clip->duration - 1)));
    const model::Transform t = model::transformAt(*clip, local);
    const double scale = m_presenter.canvasScale();
    // The custom object's own values (e.g. シェイプ's path points), then the effects.
    std::vector<const model::Effect*> sources;
    if (clip->generator) {
        sources.push_back(&*clip->generator);
    }
    for (const model::Effect& stored : clip->effects) {
        sources.push_back(&stored);
    }
    for (const model::Effect* source : sources) {
        const model::Effect& stored = *source;
        const model::EffectInfo* info = model::findEffectInfo(stored.type);
        if (!info || !stored.enabled) {
            continue;
        }
        const model::Effect e = model::effectAt(stored, local);
        for (const model::EffectParamInfo& p : info->params) {
            if (!p.previewHandle) {
                continue;
            }
            const bool shown = std::all_of(p.handleWhen.begin(), p.handleWhen.end(), [&](const auto& c) {
                const double v = e.value(c.key, info->param(c.key) ? info->param(c.key)->defaultValue : 0.0);
                return v >= c.min && v <= c.max;
            });
            if (!shown) {
                continue;
            }
            EffectPoint pt;
            pt.clip = clip->id;
            pt.effect = stored.id;
            pt.key = p.key;
            // Same mapping as the renderer: relative to the image centre, times
            // the object's scale and the preview scale (EffectContext.scaleX/Y).
            pt.scaleX = t.scaleX * scale;
            pt.scaleY = t.scaleY * scale;
            pt.rotation = b->rotation;
            using Origin = model::EffectParamInfo::HandleOrigin;
            if (p.handleOrigin == Origin::EffectInput) {
                // On the image this effect received: its centre plus a fraction of its size.
                const auto st = std::find_if(b->effectStages.begin(), b->effectStages.end(),
                                             [&](const render::EffectStage& s) { return s.effect == stored.id; });
                if (st == b->effectStages.end()) {
                    continue; // not drawn this frame (e.g. an empty image)
                }
                const QPointF onImage(st->offsetX + p.handleFractionX * st->width,
                                    st->offsetY + p.handleFractionY * st->height);
                pt.origin = QPointF(b->anchorX, b->anchorY) + rotated(onImage, b->rotation);
            } else {
                pt.origin = p.handleOrigin == Origin::ObjectAnchor ? QPointF(b->anchorX, b->anchorY)
                                                                   : QPointF(b->centerX, b->centerY);
            }
            pt.min = p.min;
            pt.max = p.max;
            const QPointF v(e.value(p.key + ".x") * pt.scaleX, e.value(p.key + ".y") * pt.scaleY);
            pt.canvas = pt.origin + rotated(v, pt.rotation);
            out.push_back(pt);
        }
    }
    return out;
}

std::optional<GizmoGeometry> PreviewInteraction::currentGizmo() const
{
    return m_tools.gizmoFor(selectedBox(), kGizmoSize / widgetPixelsPerCanvasPixel());
}

std::optional<MotionPath> PreviewInteraction::currentMotionPath() const
{
    if (m_tools.cameraMode()) {
        return std::nullopt;
    }
    const LayerBox* box = selectedBox();
    const model::Clip* clip = box ? m_session.timeline().findClip(box->clip) : nullptr;
    // Objects with a parent or on a path: their keyframed X / Y are not
    // screen positions, so no path is shown (docs/MOTION.md).
    if (!clip || clip->parent || clip->pathFollow.path) {
        return std::nullopt;
    }
    const std::int64_t local = std::clamp<std::int64_t>(m_session.timelineController().playhead() - clip->start, 0,
                                                        std::max<std::int64_t>(0, clip->duration - 1));
    return buildMotionPath(*clip, *box, static_cast<double>(local), m_presenter.canvasScale());
}

void PreviewInteraction::setCameraMode(bool on)
{
    if (on == m_tools.cameraMode()) {
        return;
    }
    m_tools.release();
    m_tools.setCameraMode(on);
    m_gesture = Hit::None;
    if (on) {
        m_view.widget()->setCursor(Qt::OpenHandCursor);
        m_view.widget()->setFocus();
    } else {
        m_view.widget()->unsetCursor();
    }
    updateOverlay();
    emit cameraModeChanged(on);
}

void PreviewInteraction::setGizmoVisible(bool on)
{
    m_tools.setGizmoVisible(on);
    updateOverlay();
}

void PreviewInteraction::setGizmoMode(GizmoMode mode)
{
    m_tools.setGizmoMode(mode);
    updateOverlay();
}

bool PreviewInteraction::resetCamera()
{
    return m_tools.resetCamera();
}

bool PreviewInteraction::wheel(double steps, Qt::KeyboardModifiers mods)
{
    if (!m_tools.cameraMode()) {
        return false;
    }
    m_tools.wheelCamera(steps, mods);
    updateOverlay();
    return true;
}

void PreviewInteraction::updateOverlay()
{
    PreviewOverlay overlay;
    if (m_tools.cameraMode()) {
        overlay.info = m_tools.cameraInfo();
    }
    if (const auto path = currentMotionPath()) {
        overlay.motionLines = path->lines;
        overlay.motionDots = path->dots;
        for (const MotionPathKey& k : path->keys) {
            overlay.motionKeys.push_back(k.canvas);
        }
        overlay.motionKeyHighlighted = m_pathHover < static_cast<int>(path->keys.size()) ? m_pathHover : -1;
    }
    if (const auto g = currentGizmo()) {
        for (const GizmoHandle& h : g->handles) {
            PreviewOverlay::Line line;
            line.points = h.line;
            line.color = h.color;
            line.closed = h.closed;
            line.highlighted = m_gizmoHover == h.axis;
            line.arrowHead = g->mode == GizmoMode::Move;
            line.squareHead = g->mode == GizmoMode::Scale;
            overlay.lines.push_back(line);
        }
    }
    const auto& tc = m_session.timelineController();
    for (const LayerBox& b : m_presenter.currentBoxes()) {
        if (b.null) {
            overlay.nullMarkers.push_back(outline(b));
        }
        if (tc.isSelected(b.clip)) {
            overlay.outlines.push_back(outline(b));
        }
    }
    if (const LayerBox* b = selectedBox(); b && overlay.outlines.size() >= 1) {
        // The handles belong to the topmost selected object: put it first.
        const QPolygonF top = outline(*b);
        std::erase(overlay.outlines, top);
        overlay.outlines.insert(overlay.outlines.begin(), top);
        overlay.handles = !b->projected; // 3D objects: moving only (3D handles come with the gizmo)
        const double up = kRotateDistance / widgetPixelsPerCanvasPixel();
        overlay.rotateHandle = QPointF(b->centerX, b->centerY) + rotated(QPointF(0, -b->height / 2.0 - up), b->rotation);
        for (const EffectPoint& pt : effectPoints()) {
            overlay.points.push_back(pt.canvas);
        }
    }
    m_view.setOverlay(overlay);
}

PreviewInteraction::Hit PreviewInteraction::hitTest(const QPointF& widgetPos, std::optional<Uuid>* clip) const
{
    const QPointF p = toCanvas(widgetPos);
    const double tol = kHandleRadius / widgetPixelsPerCanvasPixel();
    if (m_tools.cameraMode()) {
        return Hit::Camera; // camera operation takes every press
    }
    // Keyframes of the motion path: small points on top of everything,
    // except one where the object is now (that is grabbed as the object).
    if (const auto path = currentMotionPath()) {
        const LayerBox* b = selectedBox();
        const QPointF objectAt(b->anchorX, b->anchorY);
        const auto g = currentGizmo();
        for (const MotionPathKey& k : path->keys) {
            const bool atObject = length(k.canvas - (g ? g->origin : objectAt)) <= tol;
            if (!atObject && length(p - k.canvas) <= tol) {
                if (clip) {
                    *clip = selectedBox()->clip;
                }
                return Hit::PathKey;
            }
        }
    }
    // The 3D gizmo sits on top of everything.
    if (const auto g = currentGizmo(); g && hitGizmo(*g, p, tol)) {
        if (clip) {
            *clip = selectedBox()->clip;
        }
        return Hit::Gizmo;
    }
    // Effect points come first: they usually sit on top of the object.
    for (const EffectPoint& pt : effectPoints()) {
        if (length(p - pt.canvas) <= tol) {
            if (clip) {
                *clip = pt.clip;
            }
            return Hit::EffectPoint;
        }
    }
    if (const LayerBox* b = selectedBox(); b && !b->projected) {
        const QPolygonF poly = outline(*b);
        const double up = kRotateDistance / widgetPixelsPerCanvasPixel();
        const QPointF rot = QPointF(b->centerX, b->centerY) + rotated(QPointF(0, -b->height / 2.0 - up), b->rotation);
        if (length(p - rot) <= tol) {
            if (clip) {
                *clip = b->clip;
            }
            return Hit::Rotate;
        }
        for (const QPointF& corner : poly) {
            if (length(p - corner) <= tol) {
                if (clip) {
                    *clip = b->clip;
                }
                return Hit::Corner;
            }
        }
    }
    // Topmost object containing the point.
    const auto& boxes = m_presenter.currentBoxes();
    for (auto it = boxes.rbegin(); it != boxes.rend(); ++it) {
        if (outline(*it).containsPoint(p, Qt::OddEvenFill)) {
            if (clip) {
                *clip = it->clip;
            }
            return Hit::Body;
        }
    }
    return Hit::None;
}

bool PreviewInteraction::press(const QPointF& widgetPos, Qt::KeyboardModifiers mods)
{
    std::optional<Uuid> clip;
    const Hit hit = hitTest(widgetPos, &clip);
    if (hit == Hit::Camera) {
        m_gesture = m_tools.pressCamera(widgetPos, mods) ? Hit::Camera : Hit::None;
        if (m_gesture == Hit::Camera) {
            m_view.widget()->setCursor(Qt::ClosedHandCursor);
        }
        return true;
    }
    auto& tc = m_session.timelineController();
    if (hit == Hit::None) {
        if (!mods.testFlag(Qt::ControlModifier)) {
            tc.clearSelection();
        }
        return false;
    }
    if (!tc.isSelected(*clip)) {
        tc.select({*clip}, mods.testFlag(Qt::ControlModifier) ? TimelineController::SelectMode::Toggle
                                                               : TimelineController::SelectMode::Replace);
    }
    const auto loc = m_session.timeline().locate(*clip);
    if (!loc) {
        return false;
    }
    const auto& track = m_session.timeline().tracks[loc->track];
    if (track.locked) {
        emit m_session.statusMessage(tr("「%1」はロックされています").arg(QString::fromStdString(track.name)), 3000);
        return true;
    }
    const LayerBox* box = nullptr;
    for (const auto& b : m_presenter.currentBoxes()) {
        if (b.clip == *clip) {
            box = &b;
        }
    }
    if (!box) {
        return true;
    }
    m_gesture = hit;
    m_clip = clip;
    m_point.reset();
    if (hit == Hit::Gizmo) {
        const auto g = currentGizmo();
        const auto axis = g ? hitGizmo(*g, toCanvas(widgetPos), kHandleRadius / widgetPixelsPerCanvasPixel())
                            : std::nullopt;
        if (!axis) {
            m_gesture = Hit::None;
            return true;
        }
        m_tools.pressGizmo(*clip, *axis, *g, toCanvas(widgetPos));
        m_gizmoHover = axis;
        return true;
    }
    if (hit == Hit::EffectPoint) {
        const QPointF at = toCanvas(widgetPos);
        for (const EffectPoint& pt : effectPoints()) {
            if (length(at - pt.canvas) <= kHandleRadius / widgetPixelsPerCanvasPixel()) {
                m_point = pt;
                break;
            }
        }
    }
    // Animated objects: start from the placement shown at the playhead; the
    // gesture then keys the changed values at that frame.
    const model::Clip& grabbed = track.clips[loc->index];
    m_localFrame = std::clamp<std::int64_t>(m_session.timelineController().playhead() - grabbed.start, 0,
                                            std::max<std::int64_t>(0, grabbed.duration - 1));
    m_start = model::transformAt(grabbed, static_cast<double>(m_localFrame));
    m_pressCanvas = toCanvas(widgetPos);
    m_center = QPointF(box->centerX, box->centerY);
    m_halfSize = QPointF(box->width / 2.0, box->height / 2.0);
    m_rotation = box->rotation;
    m_depthScale = box->projected ? std::max(1e-6, box->depthScale) : 1.0;
    m_screenRight = box->projected ? box->screenRight : std::array<double, 3>{1, 0, 0};
    m_screenDown = box->projected ? box->screenDown : std::array<double, 3>{0, 1, 0};
    // 親子関係: the own X / Y are in the parent's (turned, scaled) coordinates.
    m_parent = render::parentTransformAt(m_session.timeline(), grabbed, m_session.timelineController().playhead(),
                                         m_session.frameRate().rational().toDouble());
    m_pathBox.reset();
    if (hit == Hit::PathKey) {
        // Grabbed a keyframe of the path: the gesture edits that frame.
        const auto path = currentMotionPath();
        const MotionPathKey* best = nullptr;
        if (path) {
            for (const MotionPathKey& k : path->keys) {
                if (!best || length(m_pressCanvas - k.canvas) < length(m_pressCanvas - best->canvas)) {
                    best = &k;
                }
            }
        }
        if (!best) {
            m_gesture = Hit::None;
            return true;
        }
        m_pathNow = m_start; // the placement at the playhead, as the path was drawn
        m_pathBox = *box;
        m_localFrame = best->frame;
        m_start = model::transformAt(grabbed, static_cast<double>(best->frame));
        const auto keyed = keyedPosition(grabbed, best->frame);
        m_start.x = keyed[0];
        m_start.y = keyed[1];
        m_start.z = keyed[2];
        m_pathHover = static_cast<int>(best - path->keys.data());
    }
    m_changed = false;
    ++m_gestureSerial;
    return true;
}

void PreviewInteraction::move(const QPointF& widgetPos, Qt::KeyboardModifiers mods)
{
    if (m_gesture == Hit::Camera) {
        m_tools.moveCamera(widgetPos, 1.0 / widgetPixelsPerCanvasPixel());
        updateOverlay();
        return;
    }
    if (m_gesture == Hit::Gizmo) {
        m_tools.moveGizmo(toCanvas(widgetPos), mods.testFlag(Qt::ShiftModifier));
        return;
    }
    if (m_gesture == Hit::None || !m_clip) {
        updateCursor(widgetPos);
        return;
    }
    const QPointF p = toCanvas(widgetPos);
    if (m_gesture == Hit::EffectPoint) {
        moveEffectPoint(p);
        return;
    }
    if (m_gesture == Hit::PathKey) {
        const model::Clip* c = m_session.timeline().findClip(*m_clip);
        if (!c || !m_pathBox) {
            return;
        }
        QPointF d = p - m_pressCanvas;
        if (mods.testFlag(Qt::ShiftModifier)) {
            (std::abs(d.x()) >= std::abs(d.y()) ? d.ry() : d.rx()) = 0;
        }
        const auto t = dragMotionPathKey(*c, *m_pathBox, m_pathNow, m_start, d, m_presenter.canvasScale());
        if (t && (*t != m_start || m_changed)) {
            // Only the moving axes change, at that keyframe's frame.
            const Uuid id = *m_clip;
            const std::int64_t frame = m_localFrame;
            const model::Transform start = m_start;
            const auto r = m_session.editTimeline(
                tr("移動経路の点の移動"),
                [&](model::Timeline& tl) {
                    const std::pair<const char*, double> axes[] = {
                        {model::param::kX, t->x}, {model::param::kY, t->y}, {model::param::kZ, t->z}};
                    const double from[] = {start.x, start.y, start.z};
                    for (std::size_t i = 0; i < 3; ++i) {
                        const model::Clip* cur = tl.findClip(id);
                        const model::Animation* a = cur ? model::animationOf(*cur, axes[i].first) : nullptr;
                        // Moved axes; and back to the start for keyed ones (dragging back).
                        if (a && (std::abs(axes[i].second - from[i]) > 1e-12 || a->find(frame))) {
                            if (auto e = model::edit::setValueAt(tl, id, axes[i].first, frame, axes[i].second); !e) {
                                return e;
                            }
                        }
                    }
                    return model::EditResult::success();
                },
                "preview-gesture:" + std::to_string(m_gestureSerial));
            m_changed = m_changed || r.ok;
        }
        updateOverlay();
        return;
    }
    // Extended objects further away move more per screen pixel.
    const double toProject = 1.0 / std::max(1e-9, m_presenter.canvasScale() * m_depthScale);
    model::Transform t = m_start;
    const bool shift = mods.testFlag(Qt::ShiftModifier);

    switch (m_gesture) {
    case Hit::Body: {
        QPointF d = (p - m_pressCanvas) * toProject;
        if (shift) {
            (std::abs(d.x()) >= std::abs(d.y()) ? d.ry() : d.rx()) = 0; // constrain to one axis
        }
        // Along the screen: for a turned camera this moves in X, Y and Z.
        double dx = d.x() * m_screenRight[0] + d.y() * m_screenDown[0];
        double dy = d.x() * m_screenRight[1] + d.y() * m_screenDown[1];
        const double dz = d.x() * m_screenRight[2] + d.y() * m_screenDown[2];
        if (m_parent != model::Transform{}) {
            const QPointF inParent = rotated(QPointF(dx, dy), -m_parent.rotation);
            dx = inParent.x() / m_parent.scaleX;
            dy = inParent.y() / m_parent.scaleY;
        }
        t.x = std::round(m_start.x + dx);
        t.y = std::round(m_start.y + dy);
        if (std::abs(dz) > 1e-9) {
            t.z = std::round(m_start.z + dz);
        }
        break;
    }
    case Hit::Corner: {
        // Mouse position in the object's own (unrotated) axes.
        const QPointF local = rotated(p - m_center, -m_rotation);
        const double fx = std::abs(local.x()) / std::max(1e-6, m_halfSize.x());
        const double fy = std::abs(local.y()) / std::max(1e-6, m_halfSize.y());
        if (shift) {
            t.scaleX = m_start.scaleX * fx;
            t.scaleY = m_start.scaleY * fy;
        } else {
            // Uniform: projection onto the diagonal keeps the corner under the cursor.
            const double diag = length(m_halfSize);
            const double f = (std::abs(local.x()) * m_halfSize.x() + std::abs(local.y()) * m_halfSize.y()) /
                             std::max(1e-6, diag * diag);
            t.scaleX = m_start.scaleX * f;
            t.scaleY = m_start.scaleY * f;
        }
        t.scaleX = std::clamp(std::round(t.scaleX * 1000.0) / 1000.0, 0.001, 100.0);
        t.scaleY = std::clamp(std::round(t.scaleY * 1000.0) / 1000.0, 0.001, 100.0);
        break;
    }
    case Hit::Rotate: {
        const QPointF a = m_pressCanvas - m_center;
        const QPointF b = p - m_center;
        double delta = (std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x())) * 180.0 / kPi;
        double angle = m_start.rotation + delta;
        if (shift) {
            angle = std::round(angle / 15.0) * 15.0;
        } else {
            angle = std::round(angle * 10.0) / 10.0;
        }
        t.rotation = angle;
        break;
    }
    case Hit::None:
    case Hit::EffectPoint:
    case Hit::Gizmo:
    case Hit::Camera:
    case Hit::PathKey: break;
    }
    if (t != m_start || m_changed) {
        apply(t);
    }
}

void PreviewInteraction::apply(const model::Transform& t)
{
    const QString label = m_gesture == Hit::Body     ? tr("オブジェクトの移動")
                          : m_gesture == Hit::Corner ? tr("オブジェクトの拡大縮小")
                                                     : tr("オブジェクトの回転");
    const Uuid id = *m_clip;
    const auto r = m_session.editTimeline(
        label, [&](model::Timeline& tl) { return model::edit::applyTransformAt(tl, id, m_localFrame, t); },
        "preview-gesture:" + std::to_string(m_gestureSerial));
    m_changed = m_changed || r.ok;
}

void PreviewInteraction::moveEffectPoint(const QPointF& canvasPos)
{
    if (!m_point) {
        return;
    }
    const EffectPoint& pt = *m_point;
    // Back to the effect's own units: undo the rotation and the scale.
    const QPointF local = rotated(canvasPos - pt.origin, -pt.rotation);
    const double vx = std::clamp(std::round(local.x() / std::max(1e-9, pt.scaleX) * 10.0) / 10.0, pt.min, pt.max);
    const double vy = std::clamp(std::round(local.y() / std::max(1e-9, pt.scaleY) * 10.0) / 10.0, pt.min, pt.max);
    const Uuid clipId = pt.clip;
    const std::string px = model::param::effect(pt.effect, pt.key + ".x");
    const std::string py = model::param::effect(pt.effect, pt.key + ".y");
    const std::int64_t frame = m_localFrame;
    const auto r = m_session.editTimeline(
        tr("エフェクトの位置の変更"),
        [&](model::Timeline& tl) {
            // Keyframed values get a keyframe at the playhead (like the panel).
            if (auto res = model::edit::setValueAt(tl, clipId, px, frame, vx); !res) {
                return res;
            }
            return model::edit::setValueAt(tl, clipId, py, frame, vy);
        },
        "preview-gesture:" + std::to_string(m_gestureSerial));
    m_changed = m_changed || r.ok;
}

void PreviewInteraction::release()
{
    if (m_gesture == Hit::Camera) {
        m_view.widget()->setCursor(Qt::OpenHandCursor);
    }
    m_tools.release();
    m_gesture = Hit::None;
    m_clip.reset();
    m_point.reset();
    m_pathBox.reset();
}

void PreviewInteraction::updateCursor(const QPointF& widgetPos)
{
    QWidget* w = m_view.widget();
    if (m_tools.cameraMode()) {
        w->setCursor(Qt::OpenHandCursor);
        return;
    }
    // Highlight the gizmo handle under the mouse.
    std::optional<GizmoAxis> hover;
    if (const auto g = currentGizmo()) {
        hover = hitGizmo(*g, toCanvas(widgetPos), kHandleRadius / widgetPixelsPerCanvasPixel());
    }
    int pathHover = -1;
    if (const auto path = currentMotionPath()) {
        const QPointF at = toCanvas(widgetPos);
        for (std::size_t i = 0; i < path->keys.size(); ++i) {
            if (length(at - path->keys[i].canvas) <= kHandleRadius / widgetPixelsPerCanvasPixel()) {
                pathHover = static_cast<int>(i);
            }
        }
    }
    if (hover != m_gizmoHover || pathHover != m_pathHover) {
        m_gizmoHover = hover;
        m_pathHover = pathHover;
        updateOverlay();
    }
    switch (hitTest(widgetPos)) {
    case Hit::Corner: w->setCursor(Qt::SizeFDiagCursor); break;
    case Hit::Rotate: w->setCursor(Qt::CrossCursor); break;
    case Hit::EffectPoint: w->setCursor(Qt::PointingHandCursor); break;
    case Hit::Body: w->setCursor(Qt::SizeAllCursor); break;
    case Hit::Gizmo: w->setCursor(Qt::PointingHandCursor); break;
    case Hit::Camera: w->setCursor(Qt::OpenHandCursor); break;
    case Hit::PathKey: w->setCursor(Qt::PointingHandCursor); break;
    case Hit::None: w->unsetCursor(); break;
    }
}

bool PreviewInteraction::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_view.widget()) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() == Qt::LeftButton) {
            press(e->position(), e->modifiers());
            return true;
        }
        break;
    }
    case QEvent::MouseMove: {
        auto* e = static_cast<QMouseEvent*>(event);
        move(e->position(), e->modifiers());
        return m_gesture != Hit::None;
    }
    case QEvent::MouseButtonRelease: {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() == Qt::LeftButton) {
            release();
            return true;
        }
        break;
    }
    case QEvent::Wheel: {
        auto* e = static_cast<QWheelEvent*>(event);
        return wheel(e->angleDelta().y() / 120.0, e->modifiers());
    }
    case QEvent::KeyPress: {
        auto* e = static_cast<QKeyEvent*>(event);
        if (e->key() == Qt::Key_Escape && m_tools.cameraMode()) {
            setCameraMode(false);
            return true;
        }
        break;
    }
    case QEvent::Resize: updateOverlay(); break;
    default: break;
    }
    return false;
}

} // namespace destiny::ui
