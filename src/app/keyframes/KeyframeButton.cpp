#include "KeyframeButton.h"

#include "AppSession.h"
#include "media/Paths.h"
#include "theme/Theme.h"
#include "timeline/TimelineController.h"

#include <QActionGroup>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace destiny::ui {

using namespace destiny::model;

std::int64_t clipLocalFrame(const Clip& clip, std::int64_t playhead)
{
    return std::clamp<std::int64_t>(playhead - clip.start, 0, std::max<std::int64_t>(0, clip.duration - 1));
}

QString interpolationLabel(Interpolation interp)
{
    switch (interp) {
    case Interpolation::Linear: return KeyframeButton::tr("直線移動（Linear）");
    case Interpolation::EaseIn: return KeyframeButton::tr("加速：ゆっくり始まる（Ease In）");
    case Interpolation::EaseOut: return KeyframeButton::tr("減速：ゆっくり止まる（Ease Out）");
    case Interpolation::EaseInOut: return KeyframeButton::tr("加減速（Easy Ease）");
    case Interpolation::Curve: return KeyframeButton::tr("曲線移動：点をなめらかに通る");
    case Interpolation::Hold: return KeyframeButton::tr("瞬間移動：次の点まで止まる（Hold）");
    }
    return {};
}

std::optional<std::int64_t> adjacentKeyframe(const Clip& clip, std::int64_t playhead, bool forward)
{
    std::optional<std::int64_t> best;
    for (const std::int64_t f : keyframeFrames(clip)) {
        if (f < 0 || f >= clip.duration) {
            continue; // kept outside a trimmed clip
        }
        const std::int64_t at = clip.start + f;
        if (forward && at > playhead && (!best || at < *best)) {
            best = at;
        } else if (!forward && at < playhead && (!best || at > *best)) {
            best = at;
        }
    }
    return best;
}

KeyframeButton::KeyframeButton(AppSession& session, QWidget* parent) : QToolButton(parent), m_session(session)
{
    setFixedSize(20, 20);
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QToolButton::clicked, this, &KeyframeButton::toggle);
    connect(&session, &AppSession::timelineChanged, this, &KeyframeButton::refresh);
    connect(&session.timelineController(), &TimelineController::playheadChanged, this, &KeyframeButton::refresh);
    refresh();
}

void KeyframeButton::setTarget(std::optional<ClipId> clip, std::string path)
{
    m_clip = clip;
    m_path = std::move(path);
    refresh();
}

const Clip* KeyframeButton::clip() const
{
    return m_clip && !m_path.empty() ? m_session.timeline().findClip(*m_clip) : nullptr;
}

void KeyframeButton::refresh()
{
    const Clip* c = clip();
    State s = State::Off;
    if (c) {
        if (const Animation* a = animationOf(*c, m_path)) {
            const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());
            s = a->find(local) ? State::OnKey : State::Animated;
        }
    }
    const auto loc = c ? m_session.timeline().locate(c->id) : std::nullopt;
    setEnabled(c != nullptr && loc && !m_session.timeline().tracks[loc->track].locked);
    m_state = s;
    const QString what = isPositionPath(m_path) ? tr("位置（X・Y）") : tr("この値");
    switch (s) {
    case State::Off: setToolTip(tr("%1にキーフレームを追加して、時間で変化させます").arg(what)); break;
    case State::Animated:
        setToolTip(tr("再生ヘッドの位置に%1のキーフレームを追加（右クリックで移動方法・前後のキー・解除）").arg(what));
        break;
    case State::OnKey:
        setToolTip(tr("再生ヘッドの位置の%1のキーフレームを削除（右クリックで移動方法・前後のキー・解除）").arg(what));
        break;
    }
    update();
}

void KeyframeButton::toggle()
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    const ClipId id = c->id;
    const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());
    const std::string path = m_path;
    if (m_state == State::OnKey) {
        m_session.editTimeline(tr("キーフレームの削除"),
                               [&](Timeline& tl) { return edit::removeKeyframe(tl, id, path, local); });
        return;
    }
    // Add a keyframe holding the value currently shown; it inherits the curve
    // of the segment it splits (setValueAt), the first one is linear.
    const double value = valueAt(*c, path, static_cast<double>(local));
    m_session.editTimeline(tr("キーフレームの追加"), [&](Timeline& tl) {
        const Clip* cur = tl.findClip(id);
        if (cur && animationOf(*cur, path)) {
            return edit::setValueAt(tl, id, path, local, value);
        }
        return edit::setKeyframe(tl, id, path, Keyframe{local, value, Interpolation::Linear});
    });
}

void KeyframeButton::populateMenu(QMenu& menu)
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    const ClipId id = c->id;
    const std::string path = m_path;
    const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());
    const Animation* a = animationOf(*c, path);

    // Curve of the segment the playhead is in (AviUtl: 移動方法 of the section),
    // so the playhead does not have to sit exactly on a keyframe.
    const auto segment = a ? segmentStart(*a, local) : std::nullopt;
    const Keyframe* segKey = segment ? a->find(*segment) : nullptr;
    QMenu* curves = menu.addMenu(tr("移動方法（この区間）"));
    curves->setEnabled(segKey != nullptr);
    auto* group = new QActionGroup(curves);
    for (const Interpolation interp : kAllInterpolations) {
        QAction* act = curves->addAction(interpolationLabel(interp));
        act->setObjectName(QStringLiteral("interp.") + QString::fromLatin1(toString(interp)));
        act->setCheckable(true);
        act->setChecked(segKey && segKey->interp == interp);
        group->addAction(act);
        const Interpolation chosen = interp;
        connect(act, &QAction::triggered, this, [this, id, path, local, chosen] {
            m_session.editTimeline(tr("移動方法の変更"), [&](Timeline& tl) {
                return edit::setSegmentInterpolation(tl, id, path, local, chosen);
            });
        });
    }
    QMenu* all = menu.addMenu(tr("移動方法（すべての区間）"));
    all->setEnabled(a != nullptr && a->keys.size() > 1);
    for (const Interpolation interp : kAllInterpolations) {
        QAction* act = all->addAction(interpolationLabel(interp));
        act->setObjectName(QStringLiteral("interpAll.") + QString::fromLatin1(toString(interp)));
        const Interpolation chosen = interp;
        connect(act, &QAction::triggered, this, [this, id, path, chosen] {
            m_session.editTimeline(tr("移動方法の変更"), [&](Timeline& tl) {
                return edit::setAllInterpolation(tl, id, path, chosen);
            });
        });
    }
    menu.addSeparator();
    const std::int64_t clipStart = c->start;
    const auto prev = a ? a->previous(local) : std::nullopt;
    const auto next = a ? a->next(local) : std::nullopt;
    QAction* goPrev = menu.addAction(tr("前のキーフレームへ"));
    goPrev->setObjectName(QStringLiteral("key.prev"));
    goPrev->setEnabled(prev.has_value());
    connect(goPrev, &QAction::triggered, this, [this, clipStart, prev] {
        m_session.timelineController().setPlayhead(std::max<std::int64_t>(0, clipStart + *prev));
    });
    QAction* goNext = menu.addAction(tr("次のキーフレームへ"));
    goNext->setObjectName(QStringLiteral("key.next"));
    goNext->setEnabled(next.has_value());
    connect(goNext, &QAction::triggered, this, [this, clipStart, next] {
        m_session.timelineController().setPlayhead(std::max<std::int64_t>(0, clipStart + *next));
    });
    menu.addSeparator();
    QAction* clear = menu.addAction(tr("アニメーションを解除（今の値で固定）"));
    clear->setObjectName(QStringLiteral("key.clear"));
    clear->setEnabled(a != nullptr);
    connect(clear, &QAction::triggered, this, [this, id, path, local] {
        m_session.editTimeline(tr("アニメーションの解除"),
                               [&](Timeline& tl) { return edit::clearAnimation(tl, id, path, local); });
    });
}

void KeyframeButton::contextMenuEvent(QContextMenuEvent* event)
{
    if (!isEnabled()) {
        return;
    }
    QMenu menu(this);
    populateMenu(menu);
    menu.exec(event->globalPos());
}

void KeyframeButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto& c = darkColors();
    const QRectF r = QRectF(rect()).adjusted(4.5, 4.5, -4.5, -4.5);
    QPainterPath diamond;
    diamond.moveTo(r.center().x(), r.top());
    diamond.lineTo(r.right(), r.center().y());
    diamond.lineTo(r.center().x(), r.bottom());
    diamond.lineTo(r.left(), r.center().y());
    diamond.closeSubpath();
    if (underMouse() && isEnabled()) {
        p.fillRect(rect(), c.hover);
    }
    QColor line = m_state == State::Off ? c.textMuted : c.accent;
    if (!isEnabled()) {
        line = c.textDisabled;
    }
    p.setPen(QPen(line, 1.4));
    p.setBrush(m_state == State::OnKey ? QBrush(line) : Qt::NoBrush);
    p.drawPath(diamond);
}

} // namespace destiny::ui
