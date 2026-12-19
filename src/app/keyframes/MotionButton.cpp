#include "MotionButton.h"

#include "AppSession.h"
#include "KeyframeButton.h"
#include "timeline/TimelineController.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <string>

namespace destiny::ui {

using namespace destiny::model;

namespace {

/// AviUtl's order.
constexpr MotionMode kListed[] = {
    MotionMode::Linear, MotionMode::EaseInOut,    MotionMode::Curve,        MotionMode::Jump,
    MotionMode::IgnoreMiddle, MotionMode::Amount, MotionMode::Random,       MotionMode::Repeat,
    MotionMode::Interpolated, MotionMode::Rotate,
};

bool hasSettings(MotionMode mode)
{
    return mode == MotionMode::Amount || mode == MotionMode::Random || mode == MotionMode::Repeat;
}

} // namespace

QString motionModeName(MotionMode mode)
{
    switch (mode) {
    case MotionMode::PerKey: return QObject::tr("キーフレームごとの補間");
    case MotionMode::Linear: return QObject::tr("直線移動");
    case MotionMode::EaseInOut: return QObject::tr("加減速移動");
    case MotionMode::Curve: return QObject::tr("曲線移動");
    case MotionMode::Jump: return QObject::tr("瞬間移動");
    case MotionMode::IgnoreMiddle: return QObject::tr("中間点無視");
    case MotionMode::Amount: return QObject::tr("移動量指定");
    case MotionMode::Random: return QObject::tr("ランダム移動");
    case MotionMode::Repeat: return QObject::tr("反復移動");
    case MotionMode::Interpolated: return QObject::tr("補間移動");
    case MotionMode::Rotate: return QObject::tr("回転");
    }
    return {};
}

QString motionModeShortName(MotionMode mode)
{
    switch (mode) {
    case MotionMode::PerKey: return QObject::tr("個別");
    case MotionMode::Linear: return QObject::tr("直線");
    case MotionMode::EaseInOut: return QObject::tr("加減速");
    case MotionMode::Curve: return QObject::tr("曲線");
    case MotionMode::Jump: return QObject::tr("瞬間");
    case MotionMode::IgnoreMiddle: return QObject::tr("中間無視");
    case MotionMode::Amount: return QObject::tr("移動量");
    case MotionMode::Random: return QObject::tr("ランダム");
    case MotionMode::Repeat: return QObject::tr("反復");
    case MotionMode::Interpolated: return QObject::tr("補間");
    case MotionMode::Rotate: return QObject::tr("回転");
    }
    return {};
}

bool isAnglePath(std::string_view path)
{
    std::string lower(path);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return lower.find("rotation") != std::string::npos || lower.find("angle") != std::string::npos ||
           lower.find("hue") != std::string::npos;
}

MotionButton::MotionButton(AppSession& session, KeyframeButton* key, QWidget* parent)
    : QToolButton(parent), m_session(session), m_key(key)
{
    setObjectName(key->objectName().isEmpty() ? QStringLiteral("motion")
                                              : key->objectName() + QStringLiteral(".motion"));
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(20);
    setMinimumWidth(44);
    connect(this, &QToolButton::clicked, this, &MotionButton::openMenu);
    connect(&session, &AppSession::timelineChanged, this, &MotionButton::refresh);
    connect(key, &KeyframeButton::targetChanged, this, [this] {
        if (!m_key->objectName().isEmpty()) {
            setObjectName(m_key->objectName() + QStringLiteral(".motion"));
        }
        refresh();
    });
    refresh();
}

const Clip* MotionButton::clip() const
{
    const auto& id = m_key->clipId();
    return id && !m_key->path().empty() ? m_session.timeline().findClip(*id) : nullptr;
}

const Animation* MotionButton::animation() const
{
    const Clip* c = clip();
    return c ? animationOf(*c, m_key->path()) : nullptr;
}

void MotionButton::refresh()
{
    const Clip* c = clip();
    const Animation* a = animation();
    const auto loc = c ? m_session.timeline().locate(c->id) : std::nullopt;
    setEnabled(c != nullptr && loc && !m_session.timeline().tracks[loc->track].locked);
    if (!a) {
        setText(tr("移動無し"));
        setToolTip(tr("移動方法（AviUtl の移動モード）: 選ぶと、オブジェクトの最初から最後へ動くようになります"));
    } else {
        QString text = motionModeShortName(a->motion.mode);
        if (motionAccelerates(a->motion.mode) && (a->motion.accelerate || a->motion.decelerate)) {
            text += a->motion.accelerate && a->motion.decelerate ? tr("±") : a->motion.accelerate ? tr("+") : tr("-");
        }
        setText(text);
        QString tip = tr("移動方法: %1").arg(motionModeName(a->motion.mode));
        if (!spatialGroup(m_key->path()).empty()) {
            tip += tr("\nX・Y・Z は同じ移動方法で動きます。補間移動では 3D 空間の軌道を一定の速さで進みます");
        }
        setToolTip(tip);
    }
    // Muted while the value does not move.
    QFont f = font();
    f.setItalic(a == nullptr);
    setFont(f);
}

void MotionButton::openMenu()
{
    QMenu menu(this);
    populateMenu(menu);
    menu.exec(mapToGlobal(QPoint(0, height())));
}

void MotionButton::apply(const Motion& motion)
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    const ClipId id = c->id;
    const std::string path = m_key->path();
    m_session.editTimeline(tr("移動方法の変更"), [&](Timeline& tl) { return edit::setMotion(tl, id, path, motion); });
}

void MotionButton::editSettings()
{
    const Animation* a = animation();
    if (!a) {
        return;
    }
    const FrameRate& rate = m_session.frameRate();
    MotionDialog dialog(a->motion, static_cast<double>(rate.num()) / static_cast<double>(rate.den()), window());
    if (dialog.exec() == QDialog::Accepted) {
        apply(dialog.motion());
    }
}

void MotionButton::populateMenu(QMenu& menu)
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    const Animation* a = animation();
    const Motion current = a ? a->motion : Motion{};
    const ClipId id = c->id;
    const std::string path = m_key->path();
    const std::int64_t local = clipLocalFrame(*c, m_session.timelineController().playhead());

    auto* group = new QActionGroup(&menu);
    QAction* none = menu.addAction(tr("移動無し"));
    none->setObjectName(QStringLiteral("motion.none"));
    none->setCheckable(true);
    none->setChecked(a == nullptr);
    group->addAction(none);
    connect(none, &QAction::triggered, this, [this, id, path, local, a] {
        if (!a) {
            return;
        }
        m_session.editTimeline(tr("移動無し（今の値で固定）"),
                               [&](Timeline& tl) { return edit::clearAnimation(tl, id, path, local); });
    });
    auto addMode = [&](MotionMode mode) {
        QAction* act = menu.addAction(motionModeName(mode));
        act->setObjectName(QStringLiteral("motion.") + QString::fromLatin1(toString(mode)));
        act->setCheckable(true);
        act->setChecked(a && current.mode == mode);
        if (mode == MotionMode::Rotate) {
            act->setEnabled(isAnglePath(path));
        }
        group->addAction(act);
        connect(act, &QAction::triggered, this, [this, current, mode] {
            Motion m = current;
            m.mode = mode;
            apply(m);
        });
    };
    for (MotionMode mode : kListed) {
        addMode(mode);
    }
    menu.addSeparator();
    addMode(MotionMode::PerKey);
    menu.addSeparator();
    const bool shaping = a && motionAccelerates(current.mode);
    QAction* acc = menu.addAction(tr("加速"));
    acc->setObjectName(QStringLiteral("motion.accelerate"));
    acc->setCheckable(true);
    acc->setChecked(current.accelerate);
    acc->setEnabled(shaping);
    connect(acc, &QAction::toggled, this, [this, current](bool on) {
        Motion m = current;
        m.accelerate = on;
        apply(m);
    });
    QAction* dec = menu.addAction(tr("減速"));
    dec->setObjectName(QStringLiteral("motion.decelerate"));
    dec->setCheckable(true);
    dec->setChecked(current.decelerate);
    dec->setEnabled(shaping);
    connect(dec, &QAction::toggled, this, [this, current](bool on) {
        Motion m = current;
        m.decelerate = on;
        apply(m);
    });
    menu.addSeparator();
    QAction* settings = menu.addAction(tr("設定…"));
    settings->setObjectName(QStringLiteral("motion.settings"));
    settings->setEnabled(a && hasSettings(current.mode));
    connect(settings, &QAction::triggered, this, &MotionButton::editSettings);
}

// ---- MotionDialog ------------------------------------------------------------------

MotionDialog::MotionDialog(const Motion& motion, double fps, QWidget* parent) : QDialog(parent), m_motion(motion)
{
    setWindowTitle(tr("%1の設定").arg(motionModeName(motion.mode)));
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    switch (motion.mode) {
    case MotionMode::Amount: {
        m_amount = new QDoubleSpinBox(this);
        m_amount->setObjectName(QStringLiteral("motion.amount"));
        m_amount->setRange(-kMaxMotionAmount, kMaxMotionAmount);
        m_amount->setDecimals(3);
        m_amount->setValue(motion.amount);
        m_perSecond = new QLabel(this);
        auto update = [this, fps] { m_perSecond->setText(tr("1秒あたり %1").arg(m_amount->value() * fps, 0, 'g', 6)); };
        connect(m_amount, &QDoubleSpinBox::valueChanged, this, update);
        update();
        form->addRow(tr("1フレームあたりの移動量"), m_amount);
        form->addRow(QString(), m_perSecond);
        layout->addWidget(new QLabel(tr("各キーフレームの値から、この量ずつ変化し続けます。"), this));
        break;
    }
    case MotionMode::Random: {
        m_interval = new QSpinBox(this);
        m_interval->setObjectName(QStringLiteral("motion.interval"));
        m_interval->setRange(1, static_cast<int>(kMaxMotionInterval));
        m_interval->setValue(static_cast<int>(motion.interval));
        m_interval->setSuffix(tr(" フレーム"));
        m_seed = new QSpinBox(this);
        m_seed->setObjectName(QStringLiteral("motion.seed"));
        m_seed->setRange(0, 999999);
        m_seed->setValue(static_cast<int>(std::min<std::uint32_t>(motion.seed, 999999)));
        m_smooth = new QCheckBox(tr("値の間をなめらかにつなぐ（手ぶれ・揺れ向け）"), this);
        m_smooth->setObjectName(QStringLiteral("motion.smooth"));
        m_smooth->setChecked(motion.smooth);
        form->addRow(tr("移動の間隔"), m_interval);
        form->addRow(tr("乱数シード"), m_seed);
        form->addRow(QString(), m_smooth);
        layout->addWidget(new QLabel(tr("前後のキーフレームの値の間で、間隔ごとにランダムな値へ移動します。"), this));
        break;
    }
    case MotionMode::Repeat: {
        m_interval = new QSpinBox(this);
        m_interval->setObjectName(QStringLiteral("motion.interval"));
        m_interval->setRange(1, static_cast<int>(kMaxMotionInterval));
        m_interval->setValue(static_cast<int>(motion.interval));
        m_interval->setSuffix(tr(" フレーム"));
        form->addRow(tr("片道にかかる時間"), m_interval);
        layout->addWidget(new QLabel(tr("前後のキーフレームの値の間を往復します（加速・減速も使えます）。"), this));
        break;
    }
    default: layout->addWidget(new QLabel(tr("この移動方法には設定はありません。"), this)); break;
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

Motion MotionDialog::motion() const
{
    Motion m = m_motion;
    if (m_amount) {
        m.amount = m_amount->value();
    }
    if (m_interval) {
        m.interval = m_interval->value();
    }
    if (m_seed) {
        m.seed = static_cast<std::uint32_t>(m_seed->value());
    }
    if (m_smooth) {
        m.smooth = m_smooth->isChecked();
    }
    return m;
}

} // namespace destiny::ui
