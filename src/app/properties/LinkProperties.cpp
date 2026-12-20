#include "LinkProperties.h"

#include "AppSession.h"
#include "PropertyWidgets.h"

#include "keyframes/KeyframeButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QSignalBlocker>

#include <algorithm>

namespace destiny::ui {

using namespace destiny::model;

QString objectDisplayName(const Clip& clip)
{
    std::string name = clip.kind == ClipKind::Text && !clip.text.empty() ? clip.text : clip.name;
    if (const auto nl = name.find('\n'); nl != std::string::npos) {
        name = name.substr(0, nl);
    }
    if (name.empty()) {
        name = "オブジェクト";
    }
    return QString::fromStdString(name.substr(0, 40));
}

LinkProperties::LinkProperties(AppSession& session, QWidget* parent)
    : QGroupBox(tr("親子関係・パス"), parent), m_session(session)
{
    setObjectName(QStringLiteral("prop.linkGroup"));
    auto* form = new QFormLayout(this);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(10, 14, 10, 10);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(6);
    m_parent = new QComboBox(this);
    m_parent->setObjectName(QStringLiteral("prop.parent"));
    m_parent->setToolTip(tr("親の位置・回転・拡大率に従って動きます。X・Y は親から見た位置になります"));
    m_path = new QComboBox(this);
    m_path->setObjectName(QStringLiteral("prop.followPath"));
    m_path->setToolTip(tr("シェイプのパス（輪郭）の上を動きます。X・Y はパスの点からのずれになります（親は使われません）"));
    m_progress = makeSpin(this, 0, 100, 1, 1, QStringLiteral(" %"));
    m_progress->setObjectName(QStringLiteral("prop.pathProgress"));
    m_progress->setToolTip(tr("パスの始まり（0%）から終わり（100%）のどこにいるか。キーフレームで動かします"));
    m_progressKey = new KeyframeButton(session, this);
    auto* row = new QWidget(this);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    h->addWidget(m_progress, 1);
    h->addWidget(m_progressKey);
    m_orient = new QCheckBox(tr("パスの向きに回転"), this);
    m_orient->setObjectName(QStringLiteral("prop.pathOrient"));
    form->addRow(tr("親"), m_parent);
    form->addRow(tr("パスに沿って移動"), m_path);
    form->addRow(tr("進み具合"), row);
    form->addRow(QString(), m_orient);

    connect(m_parent, &QComboBox::currentIndexChanged, this, [this](int) { commitParent(); });
    connect(m_path, &QComboBox::currentIndexChanged, this, [this](int) { commitPath(); });
    connect(m_orient, &QCheckBox::toggled, this, [this](bool) { commitPath(); });
    connect(m_progress, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const Clip* c = m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
        if (!c) {
            return;
        }
        const ClipId id = c->id;
        const std::int64_t local = std::clamp<std::int64_t>(m_session.timelineController().playhead() - c->start, 0,
                                                            std::max<std::int64_t>(0, c->duration - 1));
        m_session.editTimeline(
            tr("パスの進み具合の変更"),
            [&](Timeline& tl) { return edit::setValueAt(tl, id, param::kPathProgress, local, v); },
            "prop:pathProgress:" + id.toString());
    });
    connect(&session.timelineController(), &TimelineController::playheadChanged, this, &LinkProperties::reload);
    connect(&session, &AppSession::timelineChanged, this, &LinkProperties::reload);
    hide();
}

void LinkProperties::showClip(const std::optional<Uuid>& clip)
{
    m_clip = clip;
    reload();
}

void LinkProperties::reload()
{
    const Timeline& tl = m_session.timeline();
    const Clip* c = m_clip ? tl.findClip(*m_clip) : nullptr;
    setVisible(c && isVisual(c->kind));
    if (!c || !isVisual(c->kind)) {
        m_progressKey->setTarget(std::nullopt, param::kPathProgress);
        return;
    }
    {
        const QSignalBlocker b(m_parent);
        m_parent->clear();
        m_parent->addItem(tr("なし"), QString());
        for (const Track& t : tl.tracks) {
            for (const Clip& other : t.clips) {
                if (other.id == c->id || !isVisual(other.kind) || edit::wouldCycle(tl, c->id, other.id)) {
                    continue;
                }
                m_parent->addItem(objectDisplayName(other), QString::fromStdString(other.id.toString()));
            }
        }
        const int at = c->parent ? m_parent->findData(QString::fromStdString(c->parent->toString())) : 0;
        if (at < 0 && c->parent) { // a parent that is gone
            m_parent->addItem(tr("（見つかりません）"), QString::fromStdString(c->parent->toString()));
            m_parent->setCurrentIndex(m_parent->count() - 1);
        } else {
            m_parent->setCurrentIndex(std::max(0, at));
        }
    }
    {
        const QSignalBlocker b(m_path);
        m_path->clear();
        m_path->addItem(tr("なし"), QString());
        for (const Track& t : tl.tracks) {
            for (const Clip& other : t.clips) {
                if (other.id != c->id && other.generator && other.generator->type == effect_type::kShape) {
                    m_path->addItem(objectDisplayName(other), QString::fromStdString(other.id.toString()));
                }
            }
        }
        const int at = c->pathFollow.path ? m_path->findData(QString::fromStdString(c->pathFollow.path->toString())) : 0;
        m_path->setCurrentIndex(std::max(0, at));
    }
    const bool following = c->pathFollow.path.has_value();
    const std::int64_t local = std::clamp<std::int64_t>(m_session.timelineController().playhead() - c->start, 0,
                                                        std::max<std::int64_t>(0, c->duration - 1));
    {
        const QSignalBlocker b(m_progress);
        m_progress->setValue(valueAt(*c, param::kPathProgress, static_cast<double>(local)));
    }
    {
        const QSignalBlocker b(m_orient);
        m_orient->setChecked(c->pathFollow.orient);
    }
    m_progress->setEnabled(following);
    m_orient->setEnabled(following);
    m_parent->setEnabled(!following);
    m_progressKey->setTarget(following ? std::optional<Uuid>(c->id) : std::nullopt, param::kPathProgress);
}

void LinkProperties::commitParent()
{
    if (!m_clip) {
        return;
    }
    const QString chosen = m_parent->currentData().toString();
    std::optional<ClipId> parent;
    if (!chosen.isEmpty()) {
        parent = Uuid::parse(chosen.toStdString());
    }
    const ClipId id = *m_clip;
    m_session.editTimeline(tr("親の設定"), [&](Timeline& tl) { return edit::setParent(tl, id, parent); });
}

void LinkProperties::commitPath()
{
    const Clip* c = m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
    if (!c) {
        return;
    }
    PathFollow follow = c->pathFollow;
    const QString chosen = m_path->currentData().toString();
    follow.path = chosen.isEmpty() ? std::nullopt : Uuid::parse(chosen.toStdString());
    follow.orient = m_orient->isChecked();
    if (follow == c->pathFollow) {
        return;
    }
    const ClipId id = c->id;
    m_session.editTimeline(tr("パスに沿って移動の設定"), [&](Timeline& tl) { return edit::setPathFollow(tl, id, follow); });
}

} // namespace destiny::ui
