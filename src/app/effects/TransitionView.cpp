#include "TransitionView.h"

#include "AppSession.h"
#include "effects/ParamEditors.h"
#include "media/Paths.h"
#include "properties/PropertyWidgets.h"

#include "destiny/model/EffectRegistry.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

using namespace destiny::model;

TransitionView::TransitionView(AppSession& session, QWidget* parent) : QWidget(parent), m_session(session)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto* title = new QLabel(tr("シーンチェンジ（このオブジェクトの始まり）"), this);
    title->setProperty("role", QStringLiteral("emptyTitle"));
    v->addWidget(title);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_type = new QComboBox(this);
    m_type->setObjectName(QStringLiteral("fxt.type"));
    m_type->addItem(tr("なし"), QString());
    for (const EffectInfo* info : effectCatalog()) {
        if (info->target == EffectTarget::Transition) {
            m_type->addItem(fromUtf8(info->name), QString::fromStdString(info->type));
            m_type->setItemData(m_type->count() - 1, fromUtf8(info->description), Qt::ToolTipRole);
        }
    }
    form->addRow(tr("種類"), m_type);

    auto* durRow = new QWidget(this);
    auto* durLayout = new QHBoxLayout(durRow);
    durLayout->setContentsMargins(0, 0, 0, 0);
    m_duration = makeSpin(durRow, 0.01, 3600, 2, 0.1, tr(" 秒"));
    m_duration->setObjectName(QStringLiteral("fxt.duration"));
    m_frames = new QLabel(durRow);
    m_frames->setProperty("role", QStringLiteral("muted"));
    durLayout->addWidget(m_duration, 1);
    durLayout->addWidget(m_frames);
    form->addRow(tr("長さ"), durRow);
    v->addLayout(form);

    m_note = new QLabel(this);
    m_note->setObjectName(QStringLiteral("fxt.note"));
    m_note->setProperty("role", QStringLiteral("muted"));
    m_note->setWordWrap(true);
    v->addWidget(m_note);

    m_paramsHost = new QWidget(this);
    m_params = new QFormLayout(m_paramsHost);
    m_params->setContentsMargins(0, 0, 0, 0);
    m_params->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_params->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    v->addWidget(m_paramsHost);

    connect(m_type, &QComboBox::currentIndexChanged, this, [this](int i) {
        setType(m_type->itemData(i).toString().toStdString());
    });
    connect(m_duration, &QDoubleSpinBox::valueChanged, this, [this](double s) { setDurationSeconds(s); });
}

const Clip* TransitionView::currentClip() const
{
    return m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
}

bool TransitionView::editable() const
{
    const auto loc = m_clip ? m_session.timeline().locate(*m_clip) : std::nullopt;
    return loc && !m_session.timeline().tracks[loc->track].locked;
}

void TransitionView::showClip(std::optional<ClipId> clip)
{
    if (clip != m_clip) {
        m_clip = clip;
        m_shownType.clear();
        rebuildParams(Clip{}); // drop the editors of the previous clip
    }
    refresh();
}

bool TransitionView::commit(const QString& label, const std::string& mergeKey,
                            const std::function<EditResult(Timeline&)>& fn)
{
    const bool ok = static_cast<bool>(m_session.editTimeline(label, fn, mergeKey));
    refresh();
    return ok;
}

bool TransitionView::setType(const std::string& type)
{
    const Clip* c = currentClip();
    if (!c) {
        return false;
    }
    const ClipId id = c->id;
    if (type.empty()) {
        if (!c->transitionIn) {
            return true;
        }
        return commit(tr("シーンチェンジの削除"), {}, [&](Timeline& tl) { return edit::setTransition(tl, id, std::nullopt); });
    }
    const EffectInfo* info = findEffectInfo(type);
    if (!info || (c->transitionIn && c->transitionIn->effect.type == type)) {
        return info != nullptr;
    }
    Transition t;
    t.effect = makeEffect(*info);
    // Keep the length when switching type; new ones default to half a second.
    const double fps = m_session.frameRate().rational().toDouble();
    t.duration = c->transitionIn ? c->transitionIn->duration
                                 : std::max<std::int64_t>(1, std::llround(fps * 0.5));
    t.duration = std::min(t.duration, c->duration);
    return commit(tr("シーンチェンジの設定"), {}, [&](Timeline& tl) { return edit::setTransition(tl, id, t); });
}

bool TransitionView::setDurationSeconds(double seconds)
{
    const Clip* c = currentClip();
    if (!c || !c->transitionIn) {
        return false;
    }
    const double fps = m_session.frameRate().rational().toDouble();
    const auto frames = std::clamp<std::int64_t>(std::llround(seconds * fps), 1, c->duration);
    const ClipId id = c->id;
    return commit(tr("シーンチェンジの長さ"), "transition-duration:" + id.toString(),
                  [&](Timeline& tl) { return edit::setTransitionDuration(tl, id, frames); });
}

void TransitionView::rebuildParams(const Clip& clip)
{
    m_editors.clear();
    while (m_params->rowCount() > 0) {
        m_params->removeRow(0); // deletes the widgets
    }
    if (!clip.transitionIn) {
        return;
    }
    const EffectInfo* info = findEffectInfo(clip.transitionIn->effect.type);
    if (!info) {
        return;
    }
    const ClipId id = clip.id;
    ParamEditHooks hooks;
    hooks.setNumber = [this, id](const std::string& key, double value) {
        commit(tr("シーンチェンジの変更"), "transition:" + id.toString() + ":" + key,
               [&](Timeline& tl) { return edit::setTransitionParam(tl, id, key, value); });
    };
    hooks.setText = [](const std::string&, const std::string&) {}; // transitions have no text values
    for (const EffectParamInfo& p : info->params) {
        ParamEditor* editor = createParamEditor(m_session, p, id, clip.transitionIn->effect.id,
                                                QStringLiteral("fxt.") + QString::fromStdString(p.key), hooks,
                                                editable(), m_paramsHost);
        if (p.type == EffectParamType::Bool) {
            m_params->addRow(QString(), editor);
        } else {
            auto* label = new QLabel(fromUtf8(p.label), m_paramsHost);
            label->setToolTip(fromUtf8(p.description));
            m_params->addRow(label, editor);
        }
        m_editors.push_back(editor);
    }
}

void TransitionView::refresh()
{
    const Clip* c = currentClip();
    const bool visual = c && isVisual(c->kind);
    setVisible(visual);
    if (!visual) {
        return;
    }
    const bool canEdit = editable();
    const std::string type = c->transitionIn ? c->transitionIn->effect.type : std::string();
    {
        const QSignalBlocker block(m_type);
        int index = m_type->findData(QString::fromStdString(type));
        if (index < 0) { // unknown (newer version / plugin): show it, keep it
            m_type->addItem(tr("不明なシーンチェンジ（%1）").arg(fromUtf8(type)), QString::fromStdString(type));
            index = m_type->count() - 1;
        }
        m_type->setCurrentIndex(index);
    }
    m_type->setEnabled(canEdit);
    const double fps = m_session.frameRate().rational().toDouble();
    m_duration->setEnabled(canEdit && c->transitionIn);
    if (c->transitionIn) {
        setQuietly(m_duration, static_cast<double>(c->transitionIn->duration) / fps);
        m_frames->setText(tr("%1 フレーム").arg(c->transitionIn->duration));
    } else {
        m_frames->clear();
    }
    // Which picture it switches from.
    QString note;
    if (c->transitionIn) {
        const auto loc = m_session.timeline().locate(c->id);
        const Clip* prev = nullptr;
        if (loc) {
            for (const Clip& other : m_session.timeline().tracks[loc->track].clips) {
                if (other.end() == c->start && other.enabled) {
                    prev = &other;
                }
            }
        }
        note = prev ? tr("同じトラックの直前のオブジェクト「%1」から切り替わります。").arg(fromUtf8(prev->name))
                    : tr("直前に接しているオブジェクトがないため、何もない状態（下のトラック）から切り替わります。");
        if (prev && prev->kind == ClipKind::Video) {
            note += tr("前の動画は終わりを過ぎても続けて再生し、素材の最後では最後のフレームで止めます。");
        }
    }
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
    if (type != m_shownType) {
        m_shownType = type;
        rebuildParams(*c);
    }
    if (c->transitionIn) {
        for (ParamEditor* e : m_editors) {
            e->showValues(c->transitionIn->effect);
            e->setEnabled(canEdit);
        }
    }
}

} // namespace destiny::ui
