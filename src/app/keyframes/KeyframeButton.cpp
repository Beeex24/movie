#include "KeyframeButton.h"

#include "ExpressionDialog.h"

#include "AppSession.h"
#include "BezierDialog.h"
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
    emit targetChanged();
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
    switch (s) {
    case State::Off: setToolTip(tr("キーフレームを追加して、この値を時間で変化させます")); break;
    case State::Animated: setToolTip(tr("この位置にキーフレームを追加（右クリックで補間・移動・解除）")); break;
    case State::OnKey: setToolTip(tr("この位置のキーフレームを削除（右クリックで補間・移動・解除）")); break;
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
    const Keyframe* here = a ? a->find(local) : nullptr;

    // The curves of single keyframes count only while the value moves
    // "per keyframe" (移動方法); other modes shape all segments alike.
    const bool perKey = !a || a->motion.mode == MotionMode::PerKey;
    QMenu* curves = menu.addMenu(perKey ? tr("補間（次のキーフレームまで）")
                                        : tr("補間（移動方法が「キーフレームごと」の時に有効）"));
    curves->setEnabled(here != nullptr && perKey);
    auto* group = new QActionGroup(curves);
    const std::pair<Interpolation, QString> names[] = {
        {Interpolation::Linear, tr("直線（Linear）")},       {Interpolation::Hold, tr("停止（Hold）")},
        {Interpolation::EaseIn, tr("イーズイン（Ease In）")}, {Interpolation::EaseOut, tr("イーズアウト（Ease Out）")},
        {Interpolation::EaseInOut, tr("イーズインアウト（Ease In Out）")},
        {Interpolation::Smooth, tr("なめらか（Smooth）")},
        {Interpolation::Bezier, tr("ベジェ曲線（Bézier）")},
    };
    for (const auto& [interp, name] : names) {
        QAction* act = curves->addAction(name);
        act->setObjectName(QStringLiteral("interp.") + QString::fromLatin1(toString(interp)));
        act->setCheckable(true);
        act->setChecked(here && here->interp == interp);
        group->addAction(act);
        const Interpolation chosen = interp;
        connect(act, &QAction::triggered, this, [this, id, path, local, chosen] {
            m_session.editTimeline(tr("補間の変更"), [&](Timeline& tl) {
                return edit::setKeyframeInterpolation(tl, id, path, local, chosen);
            });
        });
    }
    QAction* shape = curves->addAction(tr("ベジェ曲線の形…"));
    shape->setObjectName(QStringLiteral("interp.bezierShape"));
    shape->setEnabled(here != nullptr);
    const BezierHandles current = here ? here->bezier : kDefaultBezier;
    connect(shape, &QAction::triggered, this, [this, id, path, local, current] {
        BezierDialog dialog(current, window());
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        const BezierHandles h = dialog.handles();
        m_session.editTimeline(tr("ベジェ曲線の変更"),
                               [&](Timeline& tl) { return edit::setKeyframeBezier(tl, id, path, local, h); });
    });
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
    const bool hasExpression = c->expressions.count(path) != 0;
    QAction* expr = menu.addAction(hasExpression ? tr("エクスプレッションを編集…") : tr("エクスプレッションを追加…"));
    expr->setObjectName(QStringLiteral("key.expression"));
    connect(expr, &QAction::triggered, this, [this, id, path] {
        ExpressionDialog dialog(m_session, id, path, window());
        dialog.exec();
        refresh();
    });
    QAction* noExpr = menu.addAction(tr("エクスプレッションを削除"));
    noExpr->setObjectName(QStringLiteral("key.removeExpression"));
    noExpr->setEnabled(hasExpression);
    connect(noExpr, &QAction::triggered, this, [this, id, path] {
        m_session.editTimeline(tr("エクスプレッションの削除"),
                               [&](Timeline& tl) { return edit::setExpression(tl, id, path, {}); });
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

bool KeyframeButton::hasExpression() const
{
    const Clip* c = clip();
    return c && c->expressions.count(m_path) != 0;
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
    // エクスプレッション: a small "=" mark in the corner.
    const Clip* cl = clip();
    if (cl && cl->expressions.count(m_path) != 0) {
        const QColor mark(0xE0, 0x5A, 0x4E);
        p.setPen(QPen(mark, 1.6));
        const double x0 = rect().right() - 6.5, x1 = rect().right() - 1.5, y = rect().bottom() - 4.5;
        p.drawLine(QPointF(x0, y - 1.8), QPointF(x1, y - 1.8));
        p.drawLine(QPointF(x0, y + 1.2), QPointF(x1, y + 1.2));
    }
}

} // namespace destiny::ui
