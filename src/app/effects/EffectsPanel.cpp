#include "EffectsPanel.h"

#include "AppSession.h"
#include "media/Paths.h"
#include "panels/EmptyState.h"
#include "keyframes/KeyframeButton.h"
#include "properties/PropertyWidgets.h"
#include "theme/Icons.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace destiny::ui {

using namespace destiny::model;

namespace {

QToolButton* iconButton(QWidget* parent, IconId icon, const QString& tip, const QString& name)
{
    auto* b = new QToolButton(parent);
    b->setIcon(makeIcon(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setObjectName(name);
    return b;
}

void setCheckedQuietly(QCheckBox* box, bool checked)
{
    if (box->isChecked() != checked) {
        const QSignalBlocker block(box);
        box->setChecked(checked);
    }
}

QString suffixFor(const std::string& unit)
{
    if (unit.empty()) {
        return {};
    }
    const QString u = fromUtf8(unit);
    return u == QStringLiteral("°") ? u : QStringLiteral(" ") + u;
}

} // namespace

// ---- EffectStackView -----------------------------------------------------------------------

EffectStackView::EffectStackView(AppSession& session, QString prefix, QString title, QWidget* parent)
    : QWidget(parent), m_session(session), m_prefix(std::move(prefix))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    auto* header = new QHBoxLayout;
    m_title = new QLabel(title, this);
    m_title->setProperty("role", QStringLiteral("emptyTitle"));
    m_add = iconButton(this, IconId::Plus, tr("エフェクトを追加"), m_prefix + QStringLiteral(".add"));
    m_add->setText(tr("追加"));
    m_add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setMenu(new QMenu(m_add));
    header->addWidget(m_title);
    header->addStretch(1);
    header->addWidget(m_add);
    v->addLayout(header);

    m_empty = new QLabel(tr("エフェクトはありません。「追加」から選ぶと、上から順に処理されます。"), this);
    m_empty->setProperty("role", QStringLiteral("muted"));
    m_empty->setWordWrap(true);
    v->addWidget(m_empty);

    connect(&session.timelineController(), &TimelineController::playheadChanged, this, [this] { refresh(); });

    m_cardsHost = new QWidget(this);
    m_cardsLayout = new QVBoxLayout(m_cardsHost);
    m_cardsLayout->setContentsMargins(0, 0, 0, 0);
    m_cardsLayout->setSpacing(8);
    v->addWidget(m_cardsHost);
}

const Clip* EffectStackView::currentClip() const
{
    return m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
}

bool EffectStackView::editable() const
{
    const auto loc = m_clip ? m_session.timeline().locate(*m_clip) : std::nullopt;
    return loc && !m_session.timeline().tracks[loc->track].locked;
}

void EffectStackView::showClip(std::optional<ClipId> clip)
{
    if (clip != m_clip) {
        m_clip = clip;
        m_signature.clear();
    }
    refresh();
}

void EffectStackView::commit(const QString& label, const std::string& mergeKey,
                             const std::function<EditResult(Timeline&)>& fn)
{
    m_session.editTimeline(label, fn, mergeKey);
    refresh(); // a refused edit puts the real value back
}

void EffectStackView::refresh()
{
    const Clip* c = currentClip();
    setVisible(c != nullptr);
    if (!c) {
        m_signature.clear();
        return;
    }
    std::string sig = std::to_string(static_cast<int>(c->kind)) + (editable() ? "e" : "l");
    for (const auto& e : c->effects) {
        sig += "|" + e.id.toString() + ":" + e.type;
    }
    if (sig != m_signature) {
        m_signature = sig;
        rebuild(*c);
        return;
    }
    // Same structure: update values in place.
    const double local = static_cast<double>(clipLocalFrame(*c, m_session.timelineController().playhead()));
    for (std::size_t i = 0; i < m_cards.size() && i < c->effects.size(); ++i) {
        const Effect e = effectAt(c->effects[i], local); // keyframed values as at the playhead
        Card& card = m_cards[i];
        setCheckedQuietly(card.enabled, e.enabled);
        card.enabled->parentWidget()->setProperty("effectOff", !e.enabled);
        for (auto& [key, box] : card.numbers) {
            setQuietly(box, e.value(key));
        }
        for (auto& [key, box] : card.flags) {
            setCheckedQuietly(box, e.value(key) >= 0.5);
        }
    }
}

void EffectStackView::rebuild(const Clip& clip)
{
    m_cards.clear();
    while (QLayoutItem* item = m_cardsLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->setParent(nullptr); // out of the panel now (findChild, focus chain)
            w->deleteLater();      // but deleted later: it may be sending the signal being handled
        }
        delete item;
    }
    for (std::size_t i = 0; i < clip.effects.size(); ++i) {
        m_cardsLayout->addWidget(buildCard(clip, i));
    }
    m_empty->setVisible(clip.effects.empty());
    m_add->setEnabled(editable());
    buildAddMenu(clip);
}

void EffectStackView::buildAddMenu(const Clip& clip)
{
    // The menu depends only on the clip (its id and kind). Rebuilding it while
    // one of its actions is being handled (adding an effect) would delete
    // that action under the running slot, so only rebuild for another clip.
    if (m_menuClip == clip.id) {
        return;
    }
    m_menuClip = clip.id;
    QMenu* menu = m_add->menu();
    menu->clear();
    std::string lastCategory;
    const ClipId clipId = clip.id;
    for (const EffectInfo& info : effectCatalog()) {
        if (!info.appliesTo(clip.kind)) {
            continue;
        }
        if (info.category != lastCategory) {
            menu->addSection(fromUtf8(info.category));
            lastCategory = info.category;
        }
        QAction* a = menu->addAction(fromUtf8(info.name));
        a->setObjectName(m_prefix + QStringLiteral(".add.") + QString::fromStdString(info.type));
        const std::string type = info.type;
        connect(a, &QAction::triggered, this, [this, clipId, type] {
            const EffectInfo* found = findEffectInfo(type);
            if (!found) {
                return;
            }
            Effect effect = makeEffect(*found);
            commit(tr("エフェクトの追加"), {}, [&](Timeline& tl) {
                const Clip* c = tl.findClip(clipId);
                return edit::addEffect(tl, clipId, effect, c ? c->effects.size() : 0);
            });
        });
    }
}

QWidget* EffectStackView::buildCard(const Clip& clip, std::size_t index)
{
    const Effect& effect = clip.effects[index];
    const EffectInfo* info = findEffectInfo(effect.type);
    const bool canEdit = editable();
    const ClipId clipId = clip.id;
    const EffectId effectId = effect.id;
    const QString base = m_prefix + QStringLiteral(".%1").arg(index);

    auto* card = new QFrame(m_cardsHost);
    card->setObjectName(QStringLiteral("EffectCard"));
    card->setProperty("effectOff", !effect.enabled);
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(8, 6, 6, 8);
    v->setSpacing(4);

    auto* header = new QHBoxLayout;
    header->setSpacing(2);
    const QString name = info ? fromUtf8(info->name) : tr("不明なエフェクト");
    Card c;
    c.id = effectId;
    c.enabled = new QCheckBox(name, card);
    c.enabled->setObjectName(base + QStringLiteral(".enabled"));
    c.enabled->setChecked(effect.enabled);
    c.enabled->setToolTip(tr("チェックを外すと、このエフェクトを一時的に無効にします"));
    c.enabled->setEnabled(canEdit);
    connect(c.enabled, &QCheckBox::toggled, this, [this, clipId, effectId](bool on) {
        commit(on ? tr("エフェクトを有効化") : tr("エフェクトを無効化"), {},
               [&](Timeline& tl) { return edit::setEffectEnabled(tl, clipId, effectId, on); });
    });
    header->addWidget(c.enabled, 1);

    auto* up = iconButton(card, IconId::ArrowUp, tr("上へ（先に処理）"), base + QStringLiteral(".up"));
    auto* down = iconButton(card, IconId::ArrowDown, tr("下へ（後で処理）"), base + QStringLiteral(".down"));
    auto* remove = iconButton(card, IconId::Trash, tr("削除"), base + QStringLiteral(".remove"));
    up->setEnabled(canEdit && index > 0);
    down->setEnabled(canEdit && index + 1 < clip.effects.size());
    remove->setEnabled(canEdit);
    connect(up, &QToolButton::clicked, this, [this, clipId, effectId, index] {
        commit(tr("エフェクトの順序変更"), {},
               [&](Timeline& tl) { return edit::moveEffect(tl, clipId, effectId, index - 1); });
    });
    connect(down, &QToolButton::clicked, this, [this, clipId, effectId, index] {
        commit(tr("エフェクトの順序変更"), {},
               [&](Timeline& tl) { return edit::moveEffect(tl, clipId, effectId, index + 1); });
    });
    connect(remove, &QToolButton::clicked, this, [this, clipId, effectId] {
        commit(tr("エフェクトの削除"), {}, [&](Timeline& tl) { return edit::removeEffect(tl, clipId, effectId); });
    });
    header->addWidget(up);
    header->addWidget(down);
    header->addWidget(remove);
    v->addLayout(header);

    if (!info) {
        auto* note = new QLabel(tr("このバージョンでは処理できないエフェクトです（%1）。描画では飛ばし、保存時はそのまま残します。")
                                    .arg(fromUtf8(effect.type)),
                                card);
        note->setProperty("role", QStringLiteral("warning"));
        note->setWordWrap(true);
        v->addWidget(note);
        m_cards.push_back(std::move(c));
        return card;
    }

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(4, 0, 0, 0);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(4);
    for (const EffectParamInfo& p : info->params) {
        const std::string key = p.key;
        const std::string mergeKey = "fx:" + effectId.toString() + ":" + key;
        const QString paramName = base + QStringLiteral(".") + QString::fromStdString(key);
        if (p.type == EffectParamType::Bool) {
            auto* box = new QCheckBox(fromUtf8(p.label), card);
            box->setObjectName(paramName);
            box->setChecked(effect.value(key) >= 0.5);
            box->setEnabled(canEdit);
            connect(box, &QCheckBox::toggled, this, [this, clipId, effectId, key](bool on) {
                commit(tr("エフェクトの変更"), {},
                       [&](Timeline& tl) { return edit::setEffectParam(tl, clipId, effectId, key, on ? 1.0 : 0.0); });
            });
            form->addRow(QString(), box);
            c.flags[key] = box;
            continue;
        }
        QDoubleSpinBox* box = makeSpin(card, p.min, p.max, p.decimals, p.step, suffixFor(p.unit));
        box->setObjectName(paramName);
        const double local = static_cast<double>(clipLocalFrame(clip, m_session.timelineController().playhead()));
        box->setValue(effectAt(effect, local).value(key, p.defaultValue));
        box->setEnabled(canEdit);
        box->setToolTip(tr("既定値: %1").arg(p.defaultValue));
        const std::string path = param::effect(effectId, key);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, clipId, path, mergeKey](double value) {
            const Clip* cur = m_session.timeline().findClip(clipId);
            if (!cur) {
                return;
            }
            // Keyframed parameters get a keyframe at the playhead.
            const std::int64_t at = clipLocalFrame(*cur, m_session.timelineController().playhead());
            commit(tr("エフェクトの変更"), mergeKey + "@" + std::to_string(at),
                   [&](Timeline& tl) { return edit::setValueAt(tl, clipId, path, at, value); });
        });
        auto* keyButton = new KeyframeButton(m_session, card);
        keyButton->setObjectName(paramName + QStringLiteral(".key"));
        keyButton->setTarget(clipId, path);
        auto* rowWidget = new QWidget(card);
        auto* rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(4);
        rowLayout->addWidget(box, 1);
        rowLayout->addWidget(keyButton);
        form->addRow(fromUtf8(p.label), rowWidget);
        c.numbers[key] = box;
    }
    v->addLayout(form);
    m_cards.push_back(std::move(c));
    return card;
}

// ---- EffectsPanel --------------------------------------------------------------------------

EffectsPanel::EffectsPanel(AppSession& session, QWidget* parent) : QWidget(parent), m_session(session)
{
    setObjectName(QStringLiteral("PanelBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_pages = new QStackedWidget(this);
    outer->addWidget(m_pages);

    m_pages->addWidget(new EmptyState(IconId::Effects, tr("選択されていません"),
                                      tr("クリップを選択すると、色調補正・ぼかし・シャープ・クロップなどの"
                                         "エフェクトを追加できます")));
    m_multiLabel = new QLabel(m_pages);
    m_multiLabel->setAlignment(Qt::AlignCenter);
    m_multiLabel->setProperty("role", QStringLiteral("muted"));
    m_pages->addWidget(m_multiLabel);

    auto* scroll = new QScrollArea(m_pages);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* host = new QWidget(scroll);
    host->setObjectName(QStringLiteral("PanelBody"));
    auto* v = new QVBoxLayout(host);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(14);
    m_lockNote = new QLabel(tr("このトラックはロックされているため編集できません"), host);
    m_lockNote->setProperty("role", QStringLiteral("warning"));
    m_lockNote->setWordWrap(true);
    m_visual = new EffectStackView(session, QStringLiteral("fx"), tr("映像エフェクト"), host);
    m_audio = new EffectStackView(session, QStringLiteral("afx"), tr("音声エフェクト"), host);
    v->addWidget(m_lockNote);
    v->addWidget(m_visual);
    v->addWidget(m_audio);
    v->addStretch(1);
    scroll->setWidget(host);
    m_pages->addWidget(scroll);

    connect(&session.timelineController(), &TimelineController::selectionChanged, this, &EffectsPanel::reload);
    connect(&session, &AppSession::timelineChanged, this, &EffectsPanel::reload);
    reload();
}

void EffectsPanel::reload()
{
    const Timeline& tl = m_session.timeline();
    const auto& sel = m_session.timelineController().selection();
    if (sel.empty()) {
        m_visual->showClip(std::nullopt);
        m_audio->showClip(std::nullopt);
        m_pages->setCurrentIndex(0);
        return;
    }
    const auto group = withLinkedClips(tl, {sel.front()});
    if (group.size() != sel.size()) {
        m_visual->showClip(std::nullopt);
        m_audio->showClip(std::nullopt);
        m_multiLabel->setText(tr("%1 個のクリップを選択中\n（エフェクトは 1 つずつ編集します）").arg(sel.size()));
        m_pages->setCurrentIndex(1);
        return;
    }
    std::optional<ClipId> visual;
    std::optional<ClipId> audio;
    bool locked = false;
    for (const auto& id : group) {
        const Clip* c = tl.findClip(id);
        const auto loc = tl.locate(id);
        if (!c || !loc) {
            continue;
        }
        locked = locked || tl.tracks[loc->track].locked;
        if (c->kind == ClipKind::Audio) {
            audio = audio ? audio : std::optional<ClipId>(id);
        } else {
            visual = visual ? visual : std::optional<ClipId>(id);
        }
    }
    m_lockNote->setVisible(locked);
    m_visual->showClip(visual);
    m_audio->showClip(audio);
    m_pages->setCurrentIndex(visual || audio ? 2 : 0);
}

} // namespace destiny::ui
