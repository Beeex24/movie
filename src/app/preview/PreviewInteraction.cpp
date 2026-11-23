#include "PreviewInteraction.h"

#include "destiny/model/Animate.h"

#include "AppSession.h"
#include "PreviewPresenter.h"
#include "PreviewRenderer.h"
#include "PreviewView.h"
#include "timeline/TimelineController.h"

#include "destiny/model/TimelineEdit.h"

#include <QMouseEvent>
#include <QWidget>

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
    : QObject(view.widget()), m_session(session), m_presenter(presenter), m_view(view)
{
    view.widget()->installEventFilter(this);
    view.widget()->setMouseTracking(true);
    connect(&presenter, &PreviewPresenter::frameShown, this, &PreviewInteraction::updateOverlay);
    connect(&session.timelineController(), &TimelineController::selectionChanged, this,
            &PreviewInteraction::updateOverlay);
}

QPolygonF PreviewInteraction::outline(const LayerBox& b)
{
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

void PreviewInteraction::updateOverlay()
{
    PreviewOverlay overlay;
    const auto& tc = m_session.timelineController();
    for (const LayerBox& b : m_presenter.currentBoxes()) {
        if (tc.isSelected(b.clip)) {
            overlay.outlines.push_back(outline(b));
        }
    }
    if (const LayerBox* b = selectedBox(); b && overlay.outlines.size() >= 1) {
        // The handles belong to the topmost selected object: put it first.
        const QPolygonF top = outline(*b);
        std::erase(overlay.outlines, top);
        overlay.outlines.insert(overlay.outlines.begin(), top);
        overlay.handles = true;
        const double up = kRotateDistance / widgetPixelsPerCanvasPixel();
        overlay.rotateHandle = QPointF(b->centerX, b->centerY) + rotated(QPointF(0, -b->height / 2.0 - up), b->rotation);
    }
    m_view.setOverlay(overlay);
}

PreviewInteraction::Hit PreviewInteraction::hitTest(const QPointF& widgetPos, std::optional<Uuid>* clip) const
{
    const QPointF p = toCanvas(widgetPos);
    const double tol = kHandleRadius / widgetPixelsPerCanvasPixel();
    if (const LayerBox* b = selectedBox()) {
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
    m_changed = false;
    ++m_gestureSerial;
    return true;
}

void PreviewInteraction::move(const QPointF& widgetPos, Qt::KeyboardModifiers mods)
{
    if (m_gesture == Hit::None || !m_clip) {
        updateCursor(widgetPos);
        return;
    }
    const QPointF p = toCanvas(widgetPos);
    const double toProject = 1.0 / std::max(1e-9, m_presenter.canvasScale());
    model::Transform t = m_start;
    const bool shift = mods.testFlag(Qt::ShiftModifier);

    switch (m_gesture) {
    case Hit::Body: {
        QPointF d = (p - m_pressCanvas) * toProject;
        if (shift) {
            (std::abs(d.x()) >= std::abs(d.y()) ? d.ry() : d.rx()) = 0; // constrain to one axis
        }
        t.x = std::round(m_start.x + d.x());
        t.y = std::round(m_start.y + d.y());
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
    case Hit::None: break;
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

void PreviewInteraction::release()
{
    m_gesture = Hit::None;
    m_clip.reset();
}

void PreviewInteraction::updateCursor(const QPointF& widgetPos)
{
    QWidget* w = m_view.widget();
    switch (hitTest(widgetPos)) {
    case Hit::Corner: w->setCursor(Qt::SizeFDiagCursor); break;
    case Hit::Rotate: w->setCursor(Qt::CrossCursor); break;
    case Hit::Body: w->setCursor(Qt::SizeAllCursor); break;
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
    case QEvent::Resize: updateOverlay(); break;
    default: break;
    }
    return false;
}

} // namespace destiny::ui
