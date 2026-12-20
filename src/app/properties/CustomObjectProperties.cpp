#include "CustomObjectProperties.h"

#include "AppSession.h"
#include "custom/CustomObjects.h"
#include "effects/ParamEditors.h"
#include "keyframes/KeyframeButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace destiny::ui {

using namespace destiny::model;

namespace {
QString fromUtf8(const std::string& s)
{
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
} // namespace

CustomObjectProperties::CustomObjectProperties(AppSession& session, QWidget* parent)
    : QGroupBox(tr("カスタムオブジェクト"), parent), m_session(session)
{
    setObjectName(QStringLiteral("prop.custom"));
    auto* v = new QVBoxLayout(this);
    auto* top = new QFormLayout;
    top->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_type = new QComboBox(this);
    m_type->setObjectName(QStringLiteral("prop.custom.type"));
    top->addRow(tr("種類"), m_type);
    v->addLayout(top);
    m_description = new QLabel(this);
    m_description->setObjectName(QStringLiteral("prop.custom.description"));
    m_description->setWordWrap(true);
    m_description->setProperty("role", QStringLiteral("hint"));
    v->addWidget(m_description);
    m_editorsHost = new QWidget(this);
    m_form = new QFormLayout(m_editorsHost);
    m_form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_editorsHost);

    connect(m_type, &QComboBox::activated, this, [this](int index) {
        const Clip* c = clip();
        const std::string type = m_type->itemData(index).toString().toStdString();
        if (!c || type.empty() || (c->generator && c->generator->type == type)) {
            return;
        }
        const Uuid id = c->id;
        m_session.editTimeline(tr("カスタムオブジェクトの種類の変更"),
                               [&](Timeline& tl) { return edit::setGenerator(tl, id, type); });
    });
    connect(&session, &AppSession::timelineChanged, this, &CustomObjectProperties::reload);
    connect(&session.timelineController(), &TimelineController::playheadChanged, this,
            &CustomObjectProperties::reload);
}

const Clip* CustomObjectProperties::clip() const
{
    const Clip* c = m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
    return c && c->kind == ClipKind::Custom ? c : nullptr;
}

void CustomObjectProperties::showClip(const std::optional<Uuid>& clip)
{
    m_clip = clip;
    reload();
}

void CustomObjectProperties::rebuild(const Clip& c)
{
    for (ParamEditor* e : m_editors) {
        e->deleteLater();
    }
    m_editors.clear();
    while (m_form->rowCount() > 0) {
        m_form->removeRow(0);
    }
    const Effect& g = *c.generator;
    const EffectInfo* info = findEffectInfo(g.type);
    m_builtFor = g.id.toString() + "|" + g.type;
    if (!info) {
        m_description->setText(tr("このカスタムオブジェクト（%1）は見つかりません。スクリプトのファイルが scripts "
                                  "フォルダにあるか確認してください。値はそのまま保存されます。")
                                   .arg(fromUtf8(g.type)));
        return;
    }
    m_description->setText(fromUtf8(info->description));
    const ClipId clipId = c.id;
    const EffectId genId = g.id;
    ParamEditHooks hooks;
    hooks.setNumber = [this, clipId, genId](const std::string& key, double value) {
        const Clip* cur = m_session.timeline().findClip(clipId);
        if (!cur || !cur->generator) {
            return;
        }
        const EffectInfo* inf = findEffectInfo(cur->generator->type);
        const EffectParamInfo* p = inf ? inf->paramForNumericKey(key) : nullptr;
        if (!p) {
            return;
        }
        const std::string merge = "custom:" + clipId.toString() + ":" + key;
        if (p->keyframeable()) {
            const std::int64_t at = clipLocalFrame(*cur, m_session.timelineController().playhead());
            const std::string path = param::effect(genId, key);
            m_session.editTimeline(tr("カスタムオブジェクトの変更"),
                                   [&](Timeline& tl) { return edit::setValueAt(tl, clipId, path, at, value); },
                                   merge + "@" + std::to_string(at));
        } else {
            m_session.editTimeline(tr("カスタムオブジェクトの変更"),
                                   [&](Timeline& tl) { return edit::setGeneratorParam(tl, clipId, key, value); },
                                   p->type == EffectParamType::Bool ? std::string() : merge);
        }
    };
    hooks.setText = [this, clipId](const std::string& key, const std::string& value) {
        m_session.editTimeline(tr("カスタムオブジェクトの変更"),
                               [&](Timeline& tl) { return edit::setGeneratorText(tl, clipId, key, value); });
    };
    const auto loc = m_session.timeline().locate(c.id);
    const bool editable = loc && !m_session.timeline().tracks[loc->track].locked;
    for (const EffectParamInfo& p : info->params) {
        ParamEditor* editor =
            createParamEditor(m_session, p, c.id, g.id, QStringLiteral("custom.") + QString::fromStdString(p.key), hooks,
                              editable, m_editorsHost);
        if (p.type == EffectParamType::Bool) {
            m_form->addRow(QString(), editor);
        } else {
            auto* label = new QLabel(fromUtf8(p.label), m_editorsHost);
            label->setToolTip(fromUtf8(p.description));
            m_form->addRow(label, editor);
        }
        m_editors.push_back(editor);
    }
}

void CustomObjectProperties::reload()
{
    const Clip* c = clip();
    setVisible(c != nullptr);
    if (!c) {
        return;
    }
    // The list: every generator (built-in first, then scripts).
    {
        const QSignalBlocker block(m_type);
        m_type->clear();
        for (const EffectInfo* info : generatorCatalog()) {
            m_type->addItem(fromUtf8(info->name), QString::fromStdString(info->type));
        }
        const QString current = c->generator ? QString::fromStdString(c->generator->type) : QString();
        int index = m_type->findData(current);
        if (index < 0 && !current.isEmpty()) {
            m_type->addItem(tr("（見つかりません）%1").arg(current), current);
            index = m_type->count() - 1;
        }
        m_type->setCurrentIndex(index);
    }
    if (!c->generator) {
        m_description->setText(tr("種類を選んでください"));
        return;
    }
    if (m_builtFor != c->generator->id.toString() + "|" + c->generator->type) {
        rebuild(*c);
    }
    const Effect now = effectAt(*c->generator, static_cast<double>(clipLocalFrame(*c, m_session.timelineController().playhead())));
    for (ParamEditor* e : m_editors) {
        e->showValues(now);
    }
}

} // namespace destiny::ui
