#include "TimelineCanvas.h"

#include "custom/CustomObjects.h"
#include "custom/LuaCustomObjects.h"

#include <QDesktopServices>
#include <QUrl>

#include "destiny/model/Animate.h"

#include "AppSession.h"
#include "TimelineController.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "media/MediaLibraryModel.h"
#include "media/Paths.h"
#include "media/ThumbnailCache.h"
#include "media/WaveformCache.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "tracking/MotionTrackingDialog.h"

#include "destiny/core/Timecode.h"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

using namespace destiny::model;

namespace {

constexpr int kEdgeGrab = 6;       // px from a clip edge that starts a trim
constexpr int kDragThreshold = 4;  // px before a press becomes a drag
constexpr int kSnapPixels = 8;
constexpr int kClipInset = 3;

QColor clipColor(ClipKind kind)
{
    switch (kind) {
    case ClipKind::Video: return {0x35, 0x5C, 0x7C};
    case ClipKind::Audio: return {0x3A, 0x68, 0x4C};
    case ClipKind::Image: return {0x5B, 0x4A, 0x78};
    case ClipKind::Text: return {0x78, 0x58, 0x3C};
    case ClipKind::Camera: return {0x2E, 0x6E, 0x72};
    case ClipKind::Custom: return {0x7A, 0x3E, 0x62};
    case ClipKind::Null: return {0x6A, 0x6A, 0x5A};
    }
    return {0x50, 0x50, 0x50};
}

IconId clipIcon(ClipKind kind)
{
    switch (kind) {
    case ClipKind::Video: return IconId::Media;
    case ClipKind::Audio: return IconId::Audio;
    case ClipKind::Image: return IconId::Image;
    case ClipKind::Text: return IconId::Text;
    case ClipKind::Camera: return IconId::Camera;
    case ClipKind::Custom: return IconId::Effects;
    case ClipKind::Null: return IconId::Plus;
    }
    return IconId::Media;
}

/// Ruler label: "1:05" (m:ss) at whole-second ticks, "1:05:12" (m:ss:ff)
/// when ticks are finer than a second; hours are added when needed.
QString rulerLabel(std::int64_t frame, const FrameRate& rate, bool withFrames)
{
    const std::int64_t fps = rate.nominalFps();
    const std::int64_t totalSec = frame / fps;
    const std::int64_t h = totalSec / 3600;
    const std::int64_t m = (totalSec / 60) % 60;
    const std::int64_t s = totalSec % 60;
    QString text = h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'))
                         : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
    if (withFrames) {
        text += QStringLiteral(":%1").arg(frame % fps, 2, 10, QLatin1Char('0'));
    }
    return text;
}

/// Index of a track among the tracks of its own kind.
int indexInKind(const Timeline& tl, std::size_t trackIndex)
{
    int n = 0;
    for (std::size_t i = 0; i < trackIndex; ++i) {
        n += tl.tracks[i].kind == tl.tracks[trackIndex].kind ? 1 : 0;
    }
    return n;
}

} // namespace

TimelineCanvas::TimelineCanvas(AppSession& session, ActionManager& actions, QWidget* parent)
    : QWidget(parent), m_session(session), m_controller(session.timelineController()), m_actions(actions)
{
    setObjectName(QStringLiteral("TimelineCanvas"));
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(TimelineGeometry::kRulerHeight + TimelineGeometry::kVideoTrackHeight);

    auto repaint = [this] { update(); };
    connect(&session, &AppSession::timelineChanged, this, [this] {
        clampAndNotify();
        update();
    });
    connect(&session, &AppSession::projectReplaced, this, [this] {
        cancelGesture();
        m_geom.scrollX = 0;
        m_geom.scrollY = 0;
        clampAndNotify();
    });
    connect(&m_controller, &TimelineController::selectionChanged, this, repaint);
    connect(&m_controller, &TimelineController::playheadChanged, this, [this](qint64 frame) {
        ensureFrameVisible(frame);
        update();
    });
    connect(&session.thumbnails(), &ThumbnailCache::thumbnailChanged, this, repaint);
    connect(&session.waveforms(), &WaveformCache::waveformChanged, this, repaint);
    connect(&session, &AppSession::settingsChanged, this, repaint);
}

// ---- view ------------------------------------------------------------------------------

const Timeline& TimelineCanvas::shown() const
{
    return m_preview && m_previewValid ? *m_preview : m_session.timeline();
}

int TimelineCanvas::laneWidth() const
{
    return std::max(1, width() - TimelineGeometry::kHeaderWidth);
}

int TimelineCanvas::laneHeight() const
{
    return std::max(1, height() - TimelineGeometry::kRulerHeight);
}

double TimelineCanvas::contentWidth() const
{
    // Always leave room after the last clip to drop more material.
    const std::int64_t frames = std::max(m_session.timeline().endFrame(), m_controller.playhead()) +
                                m_session.frameRate().nominalFps() * 60;
    return static_cast<double>(frames) * m_geom.pixelsPerFrame;
}

int TimelineCanvas::contentHeight() const
{
    return m_geom.contentHeight(m_session.timeline());
}

void TimelineCanvas::clampAndNotify()
{
    const auto frames = static_cast<std::int64_t>(contentWidth() / m_geom.pixelsPerFrame);
    m_geom.clampScroll(frames * 2, width(), m_session.timeline(), height());
    emit viewChanged();
}

void TimelineCanvas::setScroll(double x, int y)
{
    m_geom.scrollX = std::max(0.0, x);
    m_geom.scrollY = std::max(0, y);
    update();
}

void TimelineCanvas::zoomBy(double factor)
{
    double anchor = m_geom.frameToX(m_controller.playhead());
    if (anchor < TimelineGeometry::kHeaderWidth || anchor > width()) {
        anchor = TimelineGeometry::kHeaderWidth + laneWidth() / 2.0;
    }
    m_geom.zoomAround(factor, anchor);
    clampAndNotify();
    update();
}

void TimelineCanvas::ensureFrameVisible(std::int64_t frame)
{
    const double x = m_geom.frameToX(frame);
    const double left = TimelineGeometry::kHeaderWidth + 20;
    const double right = width() - 20;
    if (x < left) {
        m_geom.scrollX -= left - x;
    } else if (x > right) {
        m_geom.scrollX += x - right;
    } else {
        return;
    }
    clampAndNotify();
}

void TimelineCanvas::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    clampAndNotify();
}

QRect TimelineCanvas::clipRect(std::size_t trackIndex, const Clip& clip) const
{
    const Timeline& tl = shown();
    const int top = m_geom.trackTop(tl, trackIndex);
    const int h = TimelineGeometry::trackHeight(tl.tracks[trackIndex]);
    const int x1 = static_cast<int>(std::floor(m_geom.frameToX(clip.start)));
    const int x2 = static_cast<int>(std::floor(m_geom.frameToX(clip.end())));
    return {x1, top + kClipInset, std::max(2, x2 - x1 - 1), h - 2 * kClipInset};
}

// ---- hit testing ---------------------------------------------------------------------------

std::optional<TimelineCanvas::ClipHit> TimelineCanvas::hitClip(const QPoint& pos) const
{
    if (pos.x() < TimelineGeometry::kHeaderWidth) {
        return std::nullopt;
    }
    const Timeline& tl = m_session.timeline();
    const auto ti = m_geom.trackAt(tl, pos.y());
    if (!ti) {
        return std::nullopt;
    }
    for (const auto& c : tl.tracks[*ti].clips) {
        const QRect r = clipRect(*ti, c);
        const QRect grab = r.adjusted(-kEdgeGrab / 2, 0, kEdgeGrab / 2, 0);
        if (!grab.contains(pos)) {
            continue;
        }
        ClipHit hit{c.id, *ti};
        // Edges are only grabbable when the clip is wide enough to also be moved.
        if (r.width() > 3 * kEdgeGrab) {
            hit.startEdge = pos.x() <= r.left() + kEdgeGrab;
            hit.endEdge = pos.x() >= r.right() - kEdgeGrab;
        }
        return hit;
    }
    return std::nullopt;
}

QRect TimelineCanvas::headerButtonRect(std::size_t track, HeaderButton which) const
{
    const Timeline& tl = m_session.timeline();
    const int top = m_geom.trackTop(tl, track);
    const int h = TimelineGeometry::trackHeight(tl.tracks[track]);
    const int size = 20;
    const int y = top + (h - size) / 2;
    const int right = TimelineGeometry::kHeaderWidth - 8;
    if (which == HeaderButton::Toggle) {
        return {right - size, y, size, size};
    }
    return {right - 2 * size - 4, y, size, size};
}

TimelineCanvas::HeaderButton TimelineCanvas::hitHeaderButton(const QPoint& pos, std::size_t* track) const
{
    if (pos.x() >= TimelineGeometry::kHeaderWidth) {
        return HeaderButton::None;
    }
    const auto ti = m_geom.trackAt(m_session.timeline(), pos.y());
    if (!ti) {
        return HeaderButton::None;
    }
    if (track) {
        *track = *ti;
    }
    for (auto b : {HeaderButton::Lock, HeaderButton::Toggle}) {
        if (headerButtonRect(*ti, b).contains(pos)) {
            return b;
        }
    }
    return HeaderButton::None;
}

std::int64_t TimelineCanvas::snapThresholdFrames() const
{
    return std::max<std::int64_t>(0, static_cast<std::int64_t>(kSnapPixels / m_geom.pixelsPerFrame));
}

std::int64_t TimelineCanvas::snapped(std::int64_t frame, const std::vector<ClipId>& exclude)
{
    m_snapLine.reset();
    if (!m_controller.snapEnabled()) {
        return frame;
    }
    const auto pts = snapPoints(m_session.timeline(), exclude, m_controller.playhead());
    const std::int64_t s = snapFrame(frame, pts, snapThresholdFrames());
    if (s != frame || std::binary_search(pts.begin(), pts.end(), frame)) {
        m_snapLine = s;
    }
    return s;
}

// ---- mouse -------------------------------------------------------------------------------------

void TimelineCanvas::mousePressEvent(QMouseEvent* event)
{
    setFocus(Qt::MouseFocusReason);
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QPoint pos = event->position().toPoint();
    m_pressPos = pos;
    const bool ctrl = event->modifiers().testFlag(Qt::ControlModifier);
    const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);

    // Ruler: scrub the playhead.
    if (pos.y() < TimelineGeometry::kRulerHeight) {
        if (pos.x() >= TimelineGeometry::kHeaderWidth) {
            m_mode = Mode::Scrub;
            m_controller.setPlayhead(m_geom.xToFrameBoundary(pos.x()));
        }
        return;
    }

    // Track header buttons.
    std::size_t track = 0;
    const HeaderButton button = hitHeaderButton(pos, &track);
    if (button != HeaderButton::None) {
        const Track& t = m_session.timeline().tracks[track];
        if (button == HeaderButton::Lock) {
            m_controller.setTrackLocked(t.id, !t.locked);
        } else if (t.kind == TrackKind::Video) {
            m_controller.setTrackVisible(t.id, !t.visible);
        } else {
            m_controller.setTrackMuted(t.id, !t.muted);
        }
        return;
    }
    if (pos.x() < TimelineGeometry::kHeaderWidth) {
        return;
    }

    if (const auto hit = hitClip(pos)) {
        m_pressClip = hit;
        if (!m_controller.isSelected(hit->id) || ctrl || shift) {
            m_controller.select({hit->id}, ctrl ? TimelineController::SelectMode::Toggle
                                           : shift ? TimelineController::SelectMode::Add
                                                   : TimelineController::SelectMode::Replace);
        }
        const bool locked = m_session.timeline().tracks[hit->track].locked;
        if (!locked && hit->startEdge) {
            m_mode = Mode::TrimStart;
        } else if (!locked && hit->endEdge) {
            m_mode = Mode::TrimEnd;
        } else {
            m_mode = Mode::PressedClip;
        }
        m_pressBoundary = m_geom.xToFrameBoundary(pos.x());
        return;
    }

    // Empty lane: box selection or (on plain click) move the playhead.
    m_mode = Mode::PressedEmpty;
    if (!ctrl && !shift) {
        m_controller.clearSelection();
    }
}

void TimelineCanvas::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    const bool farEnough = (pos - m_pressPos).manhattanLength() >= kDragThreshold;
    switch (m_mode) {
    case Mode::None: updateHoverCursor(pos); return;
    case Mode::Scrub: m_controller.setPlayhead(m_geom.xToFrameBoundary(pos.x())); return;
    case Mode::PressedClip:
        if (farEnough && m_pressClip && !m_session.timeline().tracks[m_pressClip->track].locked) {
            m_mode = Mode::Move;
            setCursor(Qt::ClosedHandCursor);
            updateMove(pos);
        }
        return;
    case Mode::Move: updateMove(pos); return;
    case Mode::TrimStart:
    case Mode::TrimEnd:
        if (farEnough || m_preview) {
            updateTrim(pos);
        }
        return;
    case Mode::PressedEmpty:
        if (farEnough) {
            m_mode = Mode::Box;
            updateBox(pos);
        }
        return;
    case Mode::Box: updateBox(pos); return;
    }
}

void TimelineCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        finishGesture(event->position().toPoint(), event->modifiers());
    }
}

void TimelineCanvas::mouseDoubleClickEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    std::size_t track = 0;
    if (pos.x() < TimelineGeometry::kHeaderWidth && hitHeaderButton(pos, &track) == HeaderButton::None &&
        m_geom.trackAt(m_session.timeline(), pos.y())) {
        renameTrackInteractive(*m_geom.trackAt(m_session.timeline(), pos.y()));
    }
}

void TimelineCanvas::updateMove(const QPoint& pos)
{
    const Timeline& tl = m_session.timeline();
    const Clip* anchor = tl.findClip(m_pressClip->id);
    if (!anchor) {
        cancelGesture();
        return;
    }
    const auto& sel = m_controller.selection();
    std::int64_t delta = m_geom.xToFrameBoundary(pos.x()) - m_pressBoundary;

    // Never move the earliest selected clip before frame 0.
    std::int64_t earliest = anchor->start;
    for (const auto& id : sel) {
        if (const Clip* c = tl.findClip(id)) {
            earliest = std::min(earliest, c->start);
        }
    }
    delta = std::max(delta, -earliest);

    // Snap the anchor's start or end, whichever is closer to a snap point.
    if (m_controller.snapEnabled()) {
        const auto pts = snapPoints(tl, sel, m_controller.playhead());
        const std::int64_t th = snapThresholdFrames();
        const std::int64_t s = snapFrame(anchor->start + delta, pts, th);
        const std::int64_t e = snapFrame(anchor->end() + delta, pts, th);
        const std::int64_t ds = std::llabs(s - (anchor->start + delta));
        const std::int64_t de = std::llabs(e - (anchor->end() + delta));
        m_snapLine.reset();
        if (s != anchor->start + delta && (ds <= de || e == anchor->end() + delta)) {
            delta = s - anchor->start;
            m_snapLine = s;
        } else if (e != anchor->end() + delta) {
            delta = e - anchor->end();
            m_snapLine = e;
        }
        delta = std::max(delta, -earliest);
    }

    // Vertical: count tracks of the anchor's kind.
    const auto overTrack = m_geom.trackAt(tl, pos.y());
    if (overTrack && tl.tracks[*overTrack].kind == tl.tracks[m_pressClip->track].kind) {
        m_moveTrackDelta = indexInKind(tl, *overTrack) - indexInKind(tl, m_pressClip->track);
    }
    m_moveDelta = delta;

    Timeline preview = tl;
    m_previewValid = m_controller.previewMove(preview, m_moveDelta, m_moveTrackDelta,
                                               tl.tracks[m_pressClip->track].kind)
                         .ok;
    m_preview = std::move(preview);
    update();
}

void TimelineCanvas::updateTrim(const QPoint& pos)
{
    const bool start = m_mode == Mode::TrimStart;
    const Clip* clip = m_session.timeline().findClip(m_pressClip->id);
    if (!clip) {
        cancelGesture();
        return;
    }
    // Relative to where the edge was grabbed, so the edge never jumps on press.
    const std::int64_t edge = start ? clip->start : clip->end();
    std::int64_t frame = std::max<std::int64_t>(0, edge + m_geom.xToFrameBoundary(pos.x()) - m_pressBoundary);
    frame = snapped(frame, withLinkedClips(m_session.timeline(), {m_pressClip->id}));
    m_trimFrame = frame;
    Timeline preview = m_session.timeline();
    m_previewValid = m_controller.previewTrim(preview, m_pressClip->id, start, frame).ok;
    m_preview = std::move(preview);
    update();
}

void TimelineCanvas::updateBox(const QPoint& pos)
{
    m_box = QRect(m_pressPos, pos).normalized();
    update();
}

void TimelineCanvas::finishGesture(const QPoint& pos, Qt::KeyboardModifiers mods)
{
    const Mode mode = m_mode;
    const auto pressClip = m_pressClip;
    const bool validPreview = m_preview.has_value() && m_previewValid;
    const auto delta = m_moveDelta;
    const int trackDelta = m_moveTrackDelta;
    const auto trimFrame = m_trimFrame;
    cancelGesture();

    switch (mode) {
    case Mode::Move:
        if (validPreview && (delta != 0 || trackDelta != 0) && pressClip) {
            const Timeline& tl = m_session.timeline();
            m_controller.moveSelection(delta, trackDelta, tl.tracks[pressClip->track].kind);
        } else if (!validPreview) {
            emit m_session.statusMessage(tr("その位置には移動できません（他のクリップと重なるか、ロックされています）"),
                                         4000);
        }
        break;
    case Mode::TrimStart:
    case Mode::TrimEnd:
        if (validPreview && pressClip) {
            m_controller.trimClip(pressClip->id, mode == Mode::TrimStart, trimFrame);
        } else if (pressClip && (pos - m_pressPos).manhattanLength() >= kDragThreshold) {
            // Re-run on the document to surface the reason.
            m_controller.trimClip(pressClip->id, mode == Mode::TrimStart, trimFrame);
        }
        break;
    case Mode::PressedClip:
        // Plain click on an already selected clip in a multi-selection selects just it.
        if (pressClip && !mods.testFlag(Qt::ControlModifier) && !mods.testFlag(Qt::ShiftModifier)) {
            m_controller.select({pressClip->id});
        }
        break;
    case Mode::PressedEmpty: m_controller.setPlayhead(m_geom.xToFrameBoundary(pos.x())); break;
    case Mode::Box: {
        const QRect box = QRect(m_pressPos, pos).normalized();
        std::vector<ClipId> hits;
        const Timeline& tl = m_session.timeline();
        for (std::size_t t = 0; t < tl.tracks.size(); ++t) {
            for (const auto& c : tl.tracks[t].clips) {
                if (clipRect(t, c).intersects(box)) {
                    hits.push_back(c.id);
                }
            }
        }
        m_controller.select(hits, mods.testFlag(Qt::ControlModifier) || mods.testFlag(Qt::ShiftModifier)
                                      ? TimelineController::SelectMode::Add
                                      : TimelineController::SelectMode::Replace);
        break;
    }
    case Mode::Scrub:
    case Mode::None: break;
    }
    updateHoverCursor(pos);
}

void TimelineCanvas::cancelGesture()
{
    m_mode = Mode::None;
    m_pressClip.reset();
    m_preview.reset();
    m_previewValid = true;
    m_snapLine.reset();
    m_box = QRect();
    m_moveDelta = 0;
    m_moveTrackDelta = 0;
    unsetCursor();
    update();
}

void TimelineCanvas::updateHoverCursor(const QPoint& pos)
{
    std::size_t track = 0;
    if (hitHeaderButton(pos, &track) != HeaderButton::None) {
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (const auto hit = hitClip(pos)) {
        const bool locked = m_session.timeline().tracks[hit->track].locked;
        if (locked) {
            setCursor(Qt::ForbiddenCursor);
        } else if (hit->startEdge || hit->endEdge) {
            setCursor(Qt::SizeHorCursor);
        } else {
            setCursor(Qt::OpenHandCursor);
        }
        return;
    }
    unsetCursor();
}

void TimelineCanvas::wheelEvent(QWheelEvent* event)
{
    const QPoint delta = event->angleDelta();
    const int amount = delta.y() != 0 ? delta.y() : delta.x();
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        m_geom.scrollX -= amount;
    } else if (event->modifiers().testFlag(Qt::ControlModifier)) {
        m_geom.scrollY -= amount / 2;
    } else {
        // Plain wheel zooms around the cursor (one notch = 20%).
        m_geom.zoomAround(std::pow(1.2, amount / 120.0), std::max<double>(TimelineGeometry::kHeaderWidth,
                                                                           event->position().x()));
    }
    clampAndNotify();
    update();
    event->accept();
}

void TimelineCanvas::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Escape:
        if (m_mode != Mode::None) {
            cancelGesture();
        } else {
            m_controller.clearSelection();
        }
        return;
    case Qt::Key_Home: m_controller.setPlayhead(0); return;
    case Qt::Key_End: m_controller.setPlayhead(m_session.timeline().endFrame()); return;
    default: QWidget::keyPressEvent(event);
    }
}

// ---- menus ----------------------------------------------------------------------------------

void TimelineCanvas::contextMenuEvent(QContextMenuEvent* event)
{
    const QPoint pos = event->pos();
    const Timeline& tl = m_session.timeline();
    if (pos.y() < TimelineGeometry::kRulerHeight) {
        return;
    }
    const auto track = m_geom.trackAt(tl, pos.y());
    if (pos.x() < TimelineGeometry::kHeaderWidth) {
        if (track) {
            showHeaderMenu(event->globalPos(), *track);
        }
        return;
    }
    if (const auto hit = hitClip(pos)) {
        if (!m_controller.isSelected(hit->id)) {
            m_controller.select({hit->id});
        }
        showClipMenu(event->globalPos());
        return;
    }
    showLaneMenu(event->globalPos(), track, std::max<std::int64_t>(0, m_geom.xToFrameBoundary(pos.x())));
}

void TimelineCanvas::showClipMenu(const QPoint& globalPos)
{
    using namespace action_ids;
    QMenu menu(this);
    for (const QString& id : {EditSplit, QString(), EditCut, EditCopy, EditPaste, QString(), EditDelete}) {
        if (id.isEmpty()) {
            menu.addSeparator();
        } else {
            menu.addAction(m_actions.get(id));
        }
    }
    // モーショントラッキング: one video object.
    const auto& sel = m_controller.selection();
    const model::Clip* one = sel.size() == 1 ? m_session.timeline().findClip(sel.front()) : nullptr;
    if (one && one->kind == ClipKind::Video) {
        menu.addSeparator();
        const ClipId id = one->id;
        QAction* track = menu.addAction(tr("モーショントラッキング…"), this, [this, id] {
            auto* dialog = new MotionTrackingDialog(m_session, id, window());
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
        });
        track->setObjectName(QStringLiteral("clip.motionTracking"));
    }
    menu.exec(globalPos);
}

void TimelineCanvas::showLaneMenu(const QPoint& globalPos, std::optional<std::size_t> track, std::int64_t frame)
{
    QMenu menu(this);
    menu.addAction(m_actions.get(action_ids::EditPaste));
    if (track) {
        const TrackId id = m_session.timeline().tracks[*track].id;
        menu.addAction(makeIcon(IconId::Text), tr("テキストを追加"), this,
                       [this, id, frame] { m_controller.addTextClip(id, frame); });
        menu.addAction(makeIcon(IconId::Camera), tr("カメラ制御を追加"), this,
                       [this, id, frame] { m_controller.addCameraClip(id, frame); });
        QAction* shape = menu.addAction(makeIcon(IconId::Effects), tr("シェイプを追加"), this, [this, id, frame] {
            m_controller.addCustomClip(id, frame, model::effect_type::kShape);
        });
        shape->setObjectName(QStringLiteral("lane.addShape"));
        QAction* null = menu.addAction(makeIcon(IconId::Plus), tr("Nullオブジェクトを追加"), this,
                                       [this, id, frame] { m_controller.addNullClip(id, frame); });
        null->setObjectName(QStringLiteral("lane.addNull"));
        QMenu* custom = menu.addMenu(makeIcon(IconId::Effects), tr("カスタムオブジェクトを追加"));
        custom->setObjectName(QStringLiteral("menu.customObjects"));
        bool scripts = false;
        for (const model::EffectInfo* info : generatorCatalog()) {
            if (info->type == model::effect_type::kShape) {
                continue; // its own menu item
            }
            const bool script = info->type.rfind("script.", 0) == 0;
            if (script && !scripts) {
                custom->addSeparator(); // the user's Lua scripts after the built-in ones
                scripts = true;
            }
            QAction* a = custom->addAction(QString::fromStdString(info->name));
            a->setToolTip(QString::fromStdString(info->description));
            a->setObjectName(QString::fromStdString("custom:" + info->type));
            const std::string type = info->type;
            connect(a, &QAction::triggered, this,
                    [this, id, frame, type] { m_controller.addCustomClip(id, frame, type); });
        }
        custom->addSeparator();
        custom->addAction(tr("スクリプトのフォルダを開く"), this, [] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdU16String(userScriptFolder().u16string())));
        });
    }
    menu.addSeparator();
    const std::size_t index = track ? *track + 1 : m_session.timeline().tracks.size();
    menu.addAction(makeIcon(IconId::Plus), tr("映像トラックを追加"), this,
                   [this, index] { m_controller.addTrack(TrackKind::Video, index); });
    menu.addAction(makeIcon(IconId::Plus), tr("音声トラックを追加"), this,
                   [this, index] { m_controller.addTrack(TrackKind::Audio, index); });
    menu.exec(globalPos);
}

void TimelineCanvas::showHeaderMenu(const QPoint& globalPos, std::size_t track)
{
    const Track& t = m_session.timeline().tracks[track];
    const TrackId id = t.id;
    QMenu menu(this);
    menu.addAction(tr("名前を変更..."), this, [this, track] { renameTrackInteractive(track); });
    if (t.kind == TrackKind::Audio) {
        const double current = t.volume;
        menu.addAction(makeIcon(IconId::Speaker), tr("トラック音量..."), this, [this, id, current] {
            bool ok = false;
            const double percent = QInputDialog::getDouble(this, tr("トラック音量"), tr("音量（%）:"), current * 100.0,
                                                           0.0, 400.0, 0, &ok, Qt::WindowFlags(), 5.0);
            if (ok) {
                m_session.editTimeline(tr("トラック音量の変更"), [&](Timeline& tl) {
                    return edit::setTrackVolume(tl, id, percent / 100.0);
                });
            }
        });
    }
    menu.addSeparator();
    menu.addAction(makeIcon(IconId::Plus), tr("映像トラックを上に追加"), this,
                   [this, track] { m_controller.addTrack(TrackKind::Video, track); });
    menu.addAction(makeIcon(IconId::Plus), tr("映像トラックを下に追加"), this,
                   [this, track] { m_controller.addTrack(TrackKind::Video, track + 1); });
    menu.addAction(makeIcon(IconId::Plus), tr("音声トラックを下に追加"), this,
                   [this, track] { m_controller.addTrack(TrackKind::Audio, track + 1); });
    menu.addSeparator();
    auto* remove = menu.addAction(makeIcon(IconId::Close), tr("トラックを削除"), this,
                                  [this, id] { m_controller.removeTrack(id); });
    remove->setToolTip(tr("トラック上のクリップも削除されます（元に戻せます）"));
    menu.exec(globalPos);
}

void TimelineCanvas::renameTrackInteractive(std::size_t track)
{
    const Track& t = m_session.timeline().tracks[track];
    const TrackId id = t.id;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("トラック名の変更"), tr("トラック名:"), QLineEdit::Normal,
                                               fromUtf8(t.name), &ok);
    if (ok) {
        m_controller.renameTrack(id, name);
    }
}

// ---- drag & drop from the media panel --------------------------------------------------------

std::vector<AssetId> TimelineCanvas::assetIdsFrom(const QMimeData* mime) const
{
    std::vector<AssetId> ids;
    if (!mime || !mime->hasFormat(MediaLibraryModel::kAssetIdsMimeType)) {
        return ids;
    }
    const auto lines = QString::fromUtf8(mime->data(MediaLibraryModel::kAssetIdsMimeType)).split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        if (auto id = Uuid::parse(line.trimmed().toStdString())) {
            ids.push_back(*id);
        }
    }
    return ids;
}

void TimelineCanvas::dragEnterEvent(QDragEnterEvent* event)
{
    if (!assetIdsFrom(event->mimeData()).empty() || event->mimeData()->hasUrls()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    event->ignore();
}

void TimelineCanvas::dragMoveEvent(QDragMoveEvent* event)
{
    const auto ids = assetIdsFrom(event->mimeData());
    if (ids.empty()) {
        // External files: accepted, they go through the import first.
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    const QPoint pos = event->position().toPoint();
    const Timeline& tl = m_session.timeline();
    const auto track = m_geom.trackAt(tl, pos.y());
    const TrackId preferred = track ? tl.tracks[*track].id : tl.tracks.front().id;
    // A drop lands on the frame under the cursor.
    const std::int64_t frame = snapped(std::max<std::int64_t>(0, m_geom.xToFrame(pos.x())), {});
    m_dropGhost.clear();
    m_dropValid = m_controller.previewPlacement(ids, preferred, frame, &m_dropGhost).ok;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    update();
}

void TimelineCanvas::dragLeaveEvent(QDragLeaveEvent* event)
{
    m_dropGhost.clear();
    m_snapLine.reset();
    update();
    QWidget::dragLeaveEvent(event);
}

void TimelineCanvas::dropEvent(QDropEvent* event)
{
    const auto ids = assetIdsFrom(event->mimeData());
    const QPoint pos = event->position().toPoint();
    m_dropGhost.clear();
    if (ids.empty()) {
        QStringList paths;
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                paths << url.toLocalFile();
            }
        }
        if (!paths.isEmpty()) {
            m_session.importPaths(paths);
            emit m_session.statusMessage(
                tr("素材パネルに読み込みました。解析が終わったら素材パネルからタイムラインへドラッグしてください"), 6000);
        }
        event->acceptProposedAction();
        update();
        return;
    }
    const Timeline& tl = m_session.timeline();
    const auto track = m_geom.trackAt(tl, pos.y());
    const TrackId preferred = track ? tl.tracks[*track].id : tl.tracks.front().id;
    // A drop lands on the frame under the cursor.
    const std::int64_t frame = snapped(std::max<std::int64_t>(0, m_geom.xToFrame(pos.x())), {});
    m_snapLine.reset();
    m_controller.placeAssets(ids, preferred, frame);
    event->setDropAction(Qt::CopyAction);
    event->accept();
    update();
}

// ---- painting -------------------------------------------------------------------------------------

void TimelineCanvas::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), darkColors().panel);
    paintTracks(p);
    paintHeaders(p);
    paintRuler(p);
    paintOverlays(p);
}

void TimelineCanvas::paintRuler(QPainter& p)
{
    const auto& c = darkColors();
    const QRect ruler(0, 0, width(), TimelineGeometry::kRulerHeight);
    p.fillRect(ruler, c.raised);
    p.setPen(c.border);
    p.drawLine(0, ruler.bottom(), width(), ruler.bottom());

    const FrameRate& rate = m_session.frameRate();
    const std::int64_t major = m_geom.majorTickFrames(rate);
    const std::int64_t minor = std::max<std::int64_t>(1, major % 5 == 0 ? major / 5 : (major % 2 == 0 ? major / 2 : major));
    const std::int64_t first = std::max<std::int64_t>(0, m_geom.xToFrame(TimelineGeometry::kHeaderWidth));
    const std::int64_t last = m_geom.xToFrame(width()) + 1;

    p.save();
    p.setClipRect(TimelineGeometry::kHeaderWidth, 0, width(), TimelineGeometry::kRulerHeight);
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    p.setFont(small);
    for (std::int64_t f = (first / minor) * minor; f <= last; f += minor) {
        const int x = static_cast<int>(std::floor(m_geom.frameToX(f)));
        const bool isMajor = f % major == 0;
        p.setPen(isMajor ? c.textMuted : c.borderStrong);
        p.drawLine(x, ruler.bottom() - (isMajor ? 10 : 5), x, ruler.bottom());
        if (isMajor) {
            p.setPen(c.textMuted);
            p.drawText(QRect(x + 4, 2, 120, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       rulerLabel(f, rate, major % rate.nominalFps() != 0));
        }
    }
    p.restore();

    // Corner: current timecode.
    QRect corner(0, 0, TimelineGeometry::kHeaderWidth, TimelineGeometry::kRulerHeight);
    p.fillRect(corner, c.raised);
    p.setPen(c.border);
    p.drawLine(corner.right(), 0, corner.right(), corner.bottom());
    QFont mono = font();
    mono.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("DejaVu Sans Mono")});
    p.setFont(mono);
    p.setPen(c.accent);
    const auto t = frameToTime(m_controller.playhead(), rate);
    p.drawText(corner.adjusted(10, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
               QString::fromStdString(t ? formatTimecode(*t, rate) : std::string()));
}

void TimelineCanvas::paintTracks(QPainter& p)
{
    const auto& c = darkColors();
    const Timeline& tl = shown();
    const QRect lanes(TimelineGeometry::kHeaderWidth, TimelineGeometry::kRulerHeight, width(), height());
    p.save();
    p.setClipRect(lanes);

    // Track backgrounds.
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        const int top = m_geom.trackTop(tl, i);
        const int h = TimelineGeometry::trackHeight(tl.tracks[i]);
        p.fillRect(QRect(lanes.left(), top, lanes.width(), h), i % 2 == 0 ? c.panel : c.base);
        p.setPen(c.border);
        p.drawLine(lanes.left(), top + h - 1, width(), top + h - 1);
    }

    // Grid: faint lines at the ruler's major ticks.
    const std::int64_t major = m_geom.majorTickFrames(m_session.frameRate());
    const std::int64_t first = std::max<std::int64_t>(0, m_geom.xToFrame(TimelineGeometry::kHeaderWidth));
    const std::int64_t last = m_geom.xToFrame(width()) + 1;
    QColor grid = c.border;
    grid.setAlpha(110);
    p.setPen(grid);
    const int contentBottom = m_geom.trackTop(tl, tl.tracks.size());
    for (std::int64_t f = (first / major) * major; f <= last; f += major) {
        const int x = static_cast<int>(std::floor(m_geom.frameToX(f)));
        p.drawLine(x, TimelineGeometry::kRulerHeight, x, contentBottom);
    }

    // Clips.
    for (std::size_t t = 0; t < tl.tracks.size(); ++t) {
        for (const auto& clip : tl.tracks[t].clips) {
            const QRect r = clipRect(t, clip);
            if (r.right() < lanes.left() || r.left() > width()) {
                continue;
            }
            paintClip(p, r, clip, tl.tracks[t], m_controller.isSelected(clip.id), false);
        }
    }
    p.restore();
}

void TimelineCanvas::paintClip(QPainter& p, const QRect& r, const Clip& clip, const Track& track, bool selected,
                               bool ghost)
{
    const auto& c = darkColors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor fill = clipColor(clip.kind);
    if (selected) {
        fill = fill.lighter(135);
    }
    const bool dimmed = (track.kind == TrackKind::Video && !track.visible) ||
                        (track.kind == TrackKind::Audio && track.muted) || !clip.enabled;
    if (dimmed || ghost) {
        fill.setAlpha(110);
    }
    QPainterPath path;
    path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    p.fillPath(path, fill);

    p.setClipPath(path, Qt::IntersectClip);
    int textLeft = r.left() + 6;
    // Video/image clips show their thumbnail at the left edge.
    if ((clip.kind == ClipKind::Video || clip.kind == ClipKind::Image) && clip.asset && r.width() > 40) {
        const QImage thumb = m_session.thumbnails().get(*clip.asset);
        if (!thumb.isNull()) {
            QSize s = thumb.size();
            s.scale(QSize(r.width() / 2, r.height()), Qt::KeepAspectRatio);
            const QRect target(r.left(), r.top() + (r.height() - s.height()) / 2, s.width(), s.height());
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setOpacity(dimmed ? 0.4 : 0.9);
            p.drawImage(target, thumb);
            p.setOpacity(1.0);
            textLeft = target.right() + 6;
        }
    }
    // Audio: waveform, scaled by clip x track volume (what will be heard).
    if (clip.kind == ClipKind::Audio && clip.asset) {
        if (const media::Waveform* wf = m_session.waveforms().get(*clip.asset); wf && wf->binsPerSecond > 0) {
            const double fps = m_session.frameRate().rational().toDouble();
            const double sourceInSec = clip.sourceIn.toSecondsApprox();
            const double gain = std::min(2.0, clip.volume * track.volume);
            const int mid = r.top() + r.height() / 2 + 6;
            const double halfH = (r.height() - 16) / 2.0;
            QColor waveColor = c.text;
            waveColor.setAlpha(dimmed ? 60 : 150);
            p.setPen(waveColor);
            const int x0 = std::max(r.left(), TimelineGeometry::kHeaderWidth);
            const int x1 = std::min(r.right(), width());
            for (int x = x0; x <= x1; ++x) {
                const double f0 = (x - TimelineGeometry::kHeaderWidth + m_geom.scrollX) / m_geom.pixelsPerFrame;
                const double f1 = f0 + 1.0 / m_geom.pixelsPerFrame;
                const double s0 = sourceInSec + (f0 - static_cast<double>(clip.start)) / fps;
                const double s1 = sourceInSec + (f1 - static_cast<double>(clip.start)) / fps;
                auto b0 = static_cast<std::int64_t>(std::floor(s0 * wf->binsPerSecond));
                auto b1 = static_cast<std::int64_t>(std::ceil(s1 * wf->binsPerSecond));
                b0 = std::clamp<std::int64_t>(b0, 0, static_cast<std::int64_t>(wf->peaks.size()));
                b1 = std::clamp<std::int64_t>(std::max(b1, b0 + 1), 0, static_cast<std::int64_t>(wf->peaks.size()));
                int peak = 0;
                for (std::int64_t b = b0; b < b1; ++b) {
                    peak = std::max<int>(peak, wf->peaks[static_cast<std::size_t>(b)]);
                }
                const int h = static_cast<int>(std::min(1.0, peak / 255.0 * gain) * halfH);
                if (h > 0) {
                    p.drawLine(x, mid - h, x, mid + h);
                }
            }
        }
    }
    // Fade ramps: the darkened corner triangles show where it fades.
    if (clip.fade.inFrames > 0 || clip.fade.outFrames > 0) {
        p.setPen(QPen(QColor(255, 255, 255, 140), 1));
        const QColor shade(0, 0, 0, 90);
        if (clip.fade.inFrames > 0) {
            const double xe = m_geom.frameToX(clip.start + clip.fade.inFrames);
            QPolygonF tri({QPointF(r.left(), r.bottom()), QPointF(r.left(), r.top()), QPointF(xe, r.top())});
            p.setBrush(shade);
            p.drawPolygon(tri);
        }
        if (clip.fade.outFrames > 0) {
            const double xs = m_geom.frameToX(clip.end() - clip.fade.outFrames);
            QPolygonF tri({QPointF(xs, r.top()), QPointF(r.right(), r.top()), QPointF(r.right(), r.bottom())});
            p.setBrush(shade);
            p.drawPolygon(tri);
        }
        p.setBrush(Qt::NoBrush);
    }
    // シーンチェンジ: an hourglass band (two crossing diagonals) over its length.
    if (clip.transitionIn) {
        const double xe = m_geom.frameToX(clip.start + std::min(clip.transitionIn->duration, clip.duration));
        const QRectF band(QPointF(r.left(), r.top()), QPointF(std::min(xe, static_cast<double>(r.right())), r.bottom()));
        p.fillRect(band, QColor(255, 255, 255, 40));
        p.setPen(QPen(QColor(255, 255, 255, 170), 1));
        p.drawLine(band.topLeft(), band.bottomRight());
        p.drawLine(band.bottomLeft(), band.topRight());
    }
    // Missing media is called out on the clip itself.
    bool missing = false;
    if (clip.asset) {
        const MediaAsset* a = m_session.library().find(*clip.asset);
        missing = !a || a->status == AssetStatus::Missing;
    }
    if (r.width() > 24) {
        const QRect iconRect(textLeft, r.top() + 5, 14, 14);
        paintIcon(p, missing ? IconId::Warning : clipIcon(clip.kind), iconRect, missing ? c.warning : c.text);
        p.setPen(c.text);
        QString label = fromUtf8(clip.kind == ClipKind::Text ? clip.text : clip.name);
        label.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (clip.kind == ClipKind::Camera) {
            label += clip.camera.targetLayers == 0 ? tr("（下のすべてを撮影）")
                                                   : tr("（下の %1 レイヤーを撮影）").arg(clip.camera.targetLayers);
        }
        QRect textRect(iconRect.right() + 5, r.top() + 2, r.right() - iconRect.right() - 8, 20);
        // Badges at the right end: "fx" (effects; dimmed when all are off),
        // "3D" (extended drawing).
        auto badgeAt = [&](const QString& badge, bool on) {
            QFont badgeFont = p.font();
            badgeFont.setPointSizeF(badgeFont.pointSizeF() * 0.8);
            badgeFont.setBold(true);
            const int bw = QFontMetrics(badgeFont).horizontalAdvance(badge) + 8;
            const QRect badgeRect(textRect.right() - bw, r.top() + 5, bw, 14);
            p.save();
            p.setFont(badgeFont);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? QColor(0, 0, 0, 90) : QColor(0, 0, 0, 40));
            p.drawRoundedRect(badgeRect, 3, 3);
            p.setPen(on ? c.text : c.textMuted);
            p.drawText(badgeRect, Qt::AlignCenter, badge);
            p.restore();
            textRect.setRight(badgeRect.left() - 4);
        };
        if (!clip.effects.empty() && textRect.width() > 40) {
            const bool anyOn = std::any_of(clip.effects.begin(), clip.effects.end(),
                                           [](const Effect& e) { return e.enabled; });
            badgeAt(clip.effects.size() > 1 ? QStringLiteral("fx %1").arg(clip.effects.size()) : QStringLiteral("fx"),
                    anyOn);
        }
        if (clip.renderMode == RenderMode::Extended && textRect.width() > 40) {
            badgeAt(QStringLiteral("3D"), true);
        }
        p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(p.font()).elidedText(label, Qt::ElideRight, textRect.width()));
    }
    // Keyframes: small diamonds along the bottom edge (any animated value).
    if (!clip.animations.empty() || std::any_of(clip.effects.begin(), clip.effects.end(),
                                                [](const Effect& e) { return !e.animations.empty(); })) {
        const double y = r.bottom() - 6.0;
        p.save();
        p.setPen(QPen(QColor(0, 0, 0, 120), 1));
        p.setBrush(selected ? c.accent : QColor(255, 255, 255, 210));
        for (std::int64_t f : keyframeFrames(clip)) {
            if (f < 0 || f >= clip.duration) {
                continue; // kept outside a trimmed clip, not shown
            }
            const double x = m_geom.frameToX(clip.start + f);
            if (x < r.left() - 4 || x > r.right() + 4) {
                continue;
            }
            QPolygonF d({QPointF(x, y - 4), QPointF(x + 4, y), QPointF(x, y + 4), QPointF(x - 4, y)});
            p.drawPolygon(d);
        }
        p.restore();
    }
    if (track.locked) {
        // Diagonal hatch over locked clips.
        p.setPen(QPen(QColor(0, 0, 0, 70), 1));
        for (int x = r.left() - r.height(); x < r.right(); x += 8) {
            p.drawLine(x, r.bottom(), x + r.height(), r.top());
        }
    }
    p.setClipping(false);
    if (selected) {
        p.setPen(QPen(c.accent, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    } else if (clip.link) {
        // Thin top line marks clips that are linked (video + its audio).
        p.setPen(QPen(fill.lighter(160), 1));
        p.drawLine(QPointF(r.left() + 4, r.top() + 1.5), QPointF(r.right() - 4, r.top() + 1.5));
    }
    p.restore();
}

void TimelineCanvas::paintHeaders(QPainter& p)
{
    const auto& c = darkColors();
    const Timeline& tl = m_session.timeline();
    const QRect area(0, TimelineGeometry::kRulerHeight, TimelineGeometry::kHeaderWidth, height());
    p.save();
    p.setClipRect(area);
    p.fillRect(area, c.raised);
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        const Track& t = tl.tracks[i];
        const int top = m_geom.trackTop(tl, i);
        const int h = TimelineGeometry::trackHeight(t);
        const QRect row(0, top, TimelineGeometry::kHeaderWidth, h);
        // Kind stripe.
        p.fillRect(QRect(0, top, 3, h - 1), t.kind == TrackKind::Video ? clipColor(ClipKind::Video)
                                                                        : clipColor(ClipKind::Audio));
        paintIcon(p, t.kind == TrackKind::Video ? IconId::Media : IconId::Audio,
                  QRectF(10, top + (h - 14) / 2.0, 14, 14), c.textMuted);
        p.setPen(c.text);
        const QRect nameRect(30, top, TimelineGeometry::kHeaderWidth - 30 - 52, h);
        const bool showVolume = t.kind == TrackKind::Audio && std::abs(t.volume - 1.0) > 1e-9;
        const QRect textRect = showVolume ? nameRect.adjusted(0, 0, 0, -12) : nameRect;
        p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(p.font()).elidedText(fromUtf8(t.name), Qt::ElideRight, nameRect.width()));
        if (showVolume) {
            QFont small = p.font();
            small.setPointSizeF(small.pointSizeF() * 0.85);
            p.save();
            p.setFont(small);
            p.setPen(c.textMuted);
            p.drawText(nameRect.adjusted(0, 18, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                       tr("音量 %1%").arg(std::lround(t.volume * 100.0)));
            p.restore();
        }

        const QRect lockRect = headerButtonRect(i, HeaderButton::Lock);
        paintIcon(p, t.locked ? IconId::Lock : IconId::Unlock, QRectF(lockRect).adjusted(2, 2, -2, -2),
                  t.locked ? c.accent : c.textDisabled);
        const QRect toggleRect = headerButtonRect(i, HeaderButton::Toggle);
        if (t.kind == TrackKind::Video) {
            paintIcon(p, t.visible ? IconId::Eye : IconId::EyeOff, QRectF(toggleRect).adjusted(2, 2, -2, -2),
                      t.visible ? c.textMuted : c.warning);
        } else {
            paintIcon(p, t.muted ? IconId::SpeakerOff : IconId::Speaker, QRectF(toggleRect).adjusted(2, 2, -2, -2),
                      t.muted ? c.warning : c.textMuted);
        }
        p.setPen(c.border);
        p.drawLine(0, row.bottom(), row.right(), row.bottom());
    }
    p.setPen(c.border);
    p.drawLine(area.right(), area.top(), area.right(), height());
    p.restore();
}

void TimelineCanvas::paintOverlays(QPainter& p)
{
    const auto& c = darkColors();
    const Timeline& tl = m_session.timeline();
    p.save();
    p.setClipRect(TimelineGeometry::kHeaderWidth, 0, width(), height());

    // Invalid move/trim: outline where the clips would go, in the danger colour.
    if (m_preview && !m_previewValid && m_mode == Mode::Move) {
        p.setPen(QPen(c.danger, 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        const int dx = static_cast<int>(std::lround(static_cast<double>(m_moveDelta) * m_geom.pixelsPerFrame));
        for (std::size_t t = 0; t < tl.tracks.size(); ++t) {
            for (const auto& clip : tl.tracks[t].clips) {
                if (m_controller.isSelected(clip.id)) {
                    p.drawRoundedRect(clipRect(t, clip).translated(dx, 0), 4, 4);
                }
            }
        }
    }
    if (m_preview && !m_previewValid && (m_mode == Mode::TrimStart || m_mode == Mode::TrimEnd)) {
        const int x = static_cast<int>(std::floor(m_geom.frameToX(m_trimFrame)));
        p.setPen(QPen(c.danger, 2));
        p.drawLine(x, TimelineGeometry::kRulerHeight, x, height());
    }

    // Drop ghost.
    for (const auto& item : m_dropGhost) {
        const auto ti = tl.trackIndex(item.track);
        if (!ti) {
            continue;
        }
        const QRect r = clipRect(*ti, item.clip);
        if (m_dropValid) {
            paintClip(p, r, item.clip, tl.tracks[*ti], false, true);
            p.setPen(QPen(c.accent, 1.5, Qt::DashLine));
        } else {
            p.setPen(QPen(c.danger, 1.5, Qt::DashLine));
        }
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 4, 4);
    }

    // Snap guide.
    if (m_snapLine && (m_mode == Mode::Move || m_mode == Mode::TrimStart || m_mode == Mode::TrimEnd ||
                       !m_dropGhost.empty())) {
        const int x = static_cast<int>(std::floor(m_geom.frameToX(*m_snapLine)));
        p.setPen(QPen(c.accent, 1, Qt::DashLine));
        p.drawLine(x, TimelineGeometry::kRulerHeight, x, height());
    }

    // Box selection.
    if (m_mode == Mode::Box && !m_box.isEmpty()) {
        QColor fill = c.accent;
        fill.setAlpha(35);
        p.fillRect(m_box, fill);
        p.setPen(QPen(c.accent, 1));
        p.drawRect(m_box.adjusted(0, 0, -1, -1));
    }

    // Playhead (on top of everything, including the ruler).
    const int x = static_cast<int>(std::floor(m_geom.frameToX(m_controller.playhead())));
    if (x >= TimelineGeometry::kHeaderWidth) {
        p.setPen(QPen(c.accent, 1));
        p.drawLine(x, 0, x, height());
        QPainterPath handle;
        handle.moveTo(x - 6, 0);
        handle.lineTo(x + 6, 0);
        handle.lineTo(x + 6, 8);
        handle.lineTo(x, 14);
        handle.lineTo(x - 6, 8);
        handle.closeSubpath();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillPath(handle, c.accent);
    }
    p.restore();
}

} // namespace destiny::ui
