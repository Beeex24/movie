#include "EffectsPanel.h"

#include "AppSession.h"
#include "effects/EffectBrowser.h"
#include "effects/EffectCard.h"
#include "effects/TransitionView.h"
#include "keyframes/KeyframeButton.h"
#include "media/Paths.h"
#include "panels/EmptyState.h"
#include "theme/Icons.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectPreset.h"

#include <QDragEnterEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace destiny::ui {

using namespace destiny::model;

std::size_t indexForDropSlot(std::size_t from, std::size_t slot) noexcept
{
    return slot > from ? slot - 1 : slot;
}

std::filesystem::path defaultEffectPresetFolder()
{
    return toFsPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) / "presets" / "effects";
}

namespace {

std::string utf8(const QString& s)
{
    const QByteArray b = s.toUtf8();
    return {b.constData(), static_cast<std::size_t>(b.size())};
}

std::optional<EffectId> draggedEffect(const QMimeData* mime)
{
    if (!mime || !mime->hasFormat(QString::fromLatin1(kEffectDragMime))) {
        return std::nullopt;
    }
    return Uuid::parse(mime->data(QString::fromLatin1(kEffectDragMime)).toStdString());
}

} // namespace

// ---- EffectDropArea ------------------------------------------------------------------------

/// Holds the cards and accepts effect drags: a line shows where the card
/// will go; dropping moves it there (one undo step).
class EffectDropArea final : public QWidget {
public:
    EffectDropArea(std::function<bool(const EffectId&)> accepts, std::function<void(const EffectId&, std::size_t)> drop,
                   QWidget* parent)
        : QWidget(parent), m_accepts(std::move(accepts)), m_drop(std::move(drop))
    {
        setAcceptDrops(true);
        m_line = new QFrame(this);
        m_line->setObjectName(QStringLiteral("EffectDropLine"));
        m_line->setFixedHeight(3);
        m_line->setStyleSheet(QStringLiteral("background: palette(highlight); border-radius: 1px;"));
        m_line->hide();
    }

    /// Gap index under `y`: before the first card whose centre is below it.
    [[nodiscard]] std::size_t slotAt(int y) const
    {
        std::size_t slot = 0;
        for (QWidget* card : cards()) {
            if (y < card->geometry().center().y()) {
                return slot;
            }
            ++slot;
        }
        return slot;
    }

protected:
    void dragEnterEvent(QDragEnterEvent* e) override
    {
        const auto id = draggedEffect(e->mimeData());
        if (id && m_accepts(*id)) {
            e->acceptProposedAction();
            showLine(e->position().toPoint().y());
        } else {
            e->ignore();
        }
    }
    void dragMoveEvent(QDragMoveEvent* e) override
    {
        if (draggedEffect(e->mimeData())) {
            e->acceptProposedAction();
            showLine(e->position().toPoint().y());
        }
    }
    void dragLeaveEvent(QDragLeaveEvent* /*e*/) override { m_line->hide(); }
    void dropEvent(QDropEvent* e) override
    {
        m_line->hide();
        const auto id = draggedEffect(e->mimeData());
        if (!id || !m_accepts(*id)) {
            e->ignore();
            return;
        }
        e->acceptProposedAction();
        m_drop(*id, slotAt(e->position().toPoint().y()));
    }

private:
    [[nodiscard]] std::vector<QWidget*> cards() const
    {
        std::vector<QWidget*> out;
        for (QObject* o : children()) {
            auto* w = qobject_cast<QWidget*>(o);
            if (w && w != m_line && w->objectName() == QStringLiteral("EffectCard") && w->isVisible()) {
                out.push_back(w);
            }
        }
        std::sort(out.begin(), out.end(), [](QWidget* a, QWidget* b) { return a->y() < b->y(); });
        return out;
    }
    void showLine(int y)
    {
        const auto list = cards();
        const std::size_t slot = slotAt(y);
        int lineY = 0;
        if (list.empty()) {
            lineY = 0;
        } else if (slot < list.size()) {
            lineY = list[slot]->y() - 5;
        } else {
            lineY = list.back()->geometry().bottom() + 3;
        }
        m_line->setGeometry(0, std::max(0, lineY), width(), 3);
        m_line->raise();
        m_line->show();
    }

    std::function<bool(const EffectId&)> m_accepts;
    std::function<void(const EffectId&, std::size_t)> m_drop;
    QFrame* m_line = nullptr;
};

// ---- EffectStackView -----------------------------------------------------------------------

EffectStackView::EffectStackView(AppSession& session, QString prefix, QString title, QWidget* parent)
    : QWidget(parent), m_session(session), m_prefix(std::move(prefix)), m_presetFolder(defaultEffectPresetFolder())
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    auto* header = new QHBoxLayout;
    m_title = new QLabel(title, this);
    m_title->setProperty("role", QStringLiteral("emptyTitle"));
    m_add = new QToolButton(this);
    m_add->setIcon(makeIcon(IconId::Plus));
    m_add->setAutoRaise(true);
    m_add->setObjectName(m_prefix + QStringLiteral(".add"));
    m_add->setToolTip(tr("エフェクトを追加"));
    m_add->setText(tr("追加"));
    m_add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_add->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(m_add);
    menu->setToolTipsVisible(true);
    m_add->setMenu(menu);
    header->addWidget(m_title);
    header->addStretch(1);
    header->addWidget(m_add);
    v->addLayout(header);

    m_empty = new QLabel(tr("エフェクトはありません。「追加」から選ぶと、上から順に処理されます。"), this);
    m_empty->setProperty("role", QStringLiteral("muted"));
    m_empty->setWordWrap(true);
    v->addWidget(m_empty);

    connect(&session.timelineController(), &TimelineController::playheadChanged, this, [this] { refresh(); });

    m_cardsHost = new EffectDropArea([this](const EffectId& id) { return editable() && indexOf(id).has_value(); },
                                     [this](const EffectId& id, std::size_t slot) { dropEffect(id, slot); }, this);
    m_cardsHost->setObjectName(m_prefix + QStringLiteral(".cards"));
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

std::optional<std::size_t> EffectStackView::indexOf(const EffectId& id) const
{
    const Clip* c = currentClip();
    if (!c) {
        return std::nullopt;
    }
    const int i = chain::indexOf(c->effects, id);
    return i < 0 ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(i));
}

void EffectStackView::showClip(std::optional<ClipId> clip)
{
    if (clip != m_clip) {
        m_clip = clip;
        m_signature.clear();
    }
    refresh();
}

bool EffectStackView::commit(const QString& label, const std::string& mergeKey,
                             const std::function<EditResult(Timeline&)>& fn)
{
    const bool ok = static_cast<bool>(m_session.editTimeline(label, fn, mergeKey));
    refresh(); // a refused edit puts the real value back
    return ok;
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
    }
    // Values as at the playhead (keyframes evaluated).
    const double local = static_cast<double>(clipLocalFrame(*c, m_session.timelineController().playhead()));
    for (std::size_t i = 0; i < m_cards.size() && i < c->effects.size(); ++i) {
        m_cards[i]->showValues(effectAt(c->effects[i], local));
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
    // Forget collapse state of effects that are gone.
    std::set<std::string> alive;
    for (const auto& e : clip.effects) {
        if (m_collapsed.count(e.id.toString())) {
            alive.insert(e.id.toString());
        }
    }
    m_collapsed.swap(alive);

    const bool canEdit = editable();
    for (std::size_t i = 0; i < clip.effects.size(); ++i) {
        const Effect& e = clip.effects[i];
        auto* card = new EffectCard(m_session, clip, i, m_prefix, canEdit, m_collapsed.count(e.id.toString()) > 0,
                                    actionsFor(clip.id, e.id, e.type), m_cardsHost);
        m_cardsLayout->addWidget(card);
        m_cards.push_back(card);
    }
    m_empty->setVisible(clip.effects.empty());
    m_add->setEnabled(canEdit);
    buildAddMenu(clip);
}

EffectCardActions EffectStackView::actionsFor(const ClipId& clipId, const EffectId& effectId, const std::string& type)
{
    EffectCardActions a;
    a.setEnabled = [this, clipId, effectId](bool on) {
        commit(on ? tr("エフェクトを有効化") : tr("エフェクトを無効化"), {},
               [&](Timeline& tl) { return edit::setEffectEnabled(tl, clipId, effectId, on); });
    };
    a.moveTo = [this, clipId, effectId](std::size_t index) {
        commit(tr("エフェクトの順序変更"), {}, [&](Timeline& tl) { return edit::moveEffect(tl, clipId, effectId, index); });
    };
    a.remove = [this, clipId, effectId] {
        commit(tr("エフェクトの削除"), {}, [&](Timeline& tl) { return edit::removeEffect(tl, clipId, effectId); });
    };
    a.duplicate = [this, clipId, effectId] {
        commit(tr("エフェクトの複製"), {}, [&](Timeline& tl) { return edit::duplicateEffect(tl, clipId, effectId); });
    };
    a.reset = [this, clipId, effectId] {
        commit(tr("エフェクトを初期値に戻す"), {}, [&](Timeline& tl) { return edit::resetEffect(tl, clipId, effectId); });
    };
    a.rename = [this, effectId] { askRename(effectId); };
    a.savePreset = [this, effectId] { askSavePreset(effectId); };
    a.applyPreset = [this, effectId](const std::string& name) {
        if (const auto i = indexOf(effectId)) {
            applyPreset(*i, name);
        }
    };
    a.deletePreset = [this, type](const std::string& name) { askDeletePreset(type, name); };
    a.presetNames = [this, type] { return presetNames(type); };
    a.setCollapsed = [this, effectId](bool collapsed) {
        if (collapsed) {
            m_collapsed.insert(effectId.toString());
        } else {
            m_collapsed.erase(effectId.toString());
        }
    };
    a.params.setNumber = [this, clipId, effectId](const std::string& key, double value) {
        const Clip* cur = m_session.timeline().findClip(clipId);
        const Effect* fx = nullptr;
        if (cur) {
            if (const int i = chain::indexOf(cur->effects, effectId); i >= 0) {
                fx = &cur->effects[static_cast<std::size_t>(i)];
            }
        }
        const EffectInfo* info = fx ? findEffectInfo(fx->type) : nullptr;
        const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr;
        if (!p) {
            return;
        }
        const std::string mergeKey = "fx:" + effectId.toString() + ":" + key;
        if (p->keyframeable()) {
            // Animated values get a keyframe at the playhead.
            const std::int64_t at = clipLocalFrame(*cur, m_session.timelineController().playhead());
            const std::string path = param::effect(effectId, key);
            commit(tr("エフェクトの変更"), mergeKey + "@" + std::to_string(at),
                   [&](Timeline& tl) { return edit::setValueAt(tl, clipId, path, at, value); });
        } else {
            commit(tr("エフェクトの変更"), p->type == EffectParamType::Bool ? std::string() : mergeKey,
                   [&](Timeline& tl) { return edit::setEffectParam(tl, clipId, effectId, key, value); });
        }
    };
    a.params.setText = [this, clipId, effectId](const std::string& key, const std::string& value) {
        commit(tr("エフェクトの文字の変更"), {},
               [&](Timeline& tl) { return edit::setEffectText(tl, clipId, effectId, key, value); });
    };
    return a;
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
    QAction* browse = menu->addAction(makeIcon(IconId::Search), tr("検索して追加…"));
    browse->setObjectName(m_prefix + QStringLiteral(".add.browse"));
    browse->setToolTip(tr("名前や説明で探して、説明を見ながら追加します"));
    connect(browse, &QAction::triggered, this, [this] {
        QMetaObject::invokeMethod(this, [this] { openBrowser(); }, Qt::QueuedConnection);
    });
    menu->addSeparator();
    for (const EffectCategory cat : allCategories()) {
        QMenu* sub = nullptr;
        for (const EffectInfo* info : effectCatalog()) {
            if (info->category != cat || !info->appliesTo(clip.kind)) {
                continue;
            }
            if (!sub) {
                sub = menu->addMenu(fromUtf8(categoryName(cat)));
                sub->setToolTipsVisible(true);
                sub->menuAction()->setObjectName(m_prefix + QStringLiteral(".add.category.%1").arg(static_cast<int>(cat)));
            }
            QAction* a = sub->addAction(fromUtf8(info->name));
            a->setObjectName(m_prefix + QStringLiteral(".add.") + QString::fromStdString(info->type));
            a->setToolTip(fromUtf8(info->description));
            a->setStatusTip(fromUtf8(info->description));
            const std::string type = info->type;
            connect(a, &QAction::triggered, this, [this, type] { addEffect(type); });
        }
    }
}

bool EffectStackView::addEffect(const std::string& type)
{
    const EffectInfo* found = findEffectInfo(type);
    if (!found || !m_clip) {
        return false;
    }
    const Effect effect = makeEffect(*found);
    const ClipId clipId = *m_clip;
    return commit(tr("エフェクトの追加"), {}, [&](Timeline& tl) {
        const Clip* c = tl.findClip(clipId);
        return edit::addEffect(tl, clipId, effect, c ? c->effects.size() : 0);
    });
}

void EffectStackView::openBrowser()
{
    const Clip* c = currentClip();
    if (!c || !editable()) {
        return;
    }
    EffectBrowser browser(c->kind, window());
    if (browser.exec() == QDialog::Accepted && !browser.selectedType().empty()) {
        addEffect(browser.selectedType());
    }
}

bool EffectStackView::renameEffect(std::size_t index, const std::string& name)
{
    const Clip* c = currentClip();
    if (!c || index >= c->effects.size()) {
        return false;
    }
    const ClipId clipId = c->id;
    const EffectId effectId = c->effects[index].id;
    return commit(tr("エフェクト名の変更"), {}, [&](Timeline& tl) { return edit::renameEffect(tl, clipId, effectId, name); });
}

bool EffectStackView::dropEffect(const EffectId& id, std::size_t slot)
{
    const auto from = indexOf(id);
    if (!from || !editable()) {
        return false;
    }
    const std::size_t to = indexForDropSlot(*from, slot);
    if (to == *from) {
        return true; // dropped where it was: nothing to undo
    }
    const ClipId clipId = *m_clip;
    return commit(tr("エフェクトの順序変更"), {}, [&](Timeline& tl) { return edit::moveEffect(tl, clipId, id, to); });
}

QString EffectStackView::savePreset(std::size_t index, const std::string& name, const std::string& description)
{
    const Clip* c = currentClip();
    if (!c || index >= c->effects.size()) {
        return tr("エフェクトが見つかりません");
    }
    std::string trimmed = name;
    trimmed.erase(0, trimmed.find_first_not_of(" \t"));
    trimmed.erase(trimmed.find_last_not_of(" \t") + 1);
    if (trimmed.empty()) {
        return tr("プリセット名を入力してください");
    }
    // Saved values are the stored ones (not the keyframed value at the playhead).
    const EffectPreset preset = presetFromEffect(c->effects[index], trimmed, description);
    const std::string err = model::savePreset(m_presetFolder, preset);
    if (!err.empty()) {
        emit m_session.statusMessage(tr("プリセットを保存できませんでした: %1").arg(fromUtf8(err)), 6000);
        return fromUtf8(err);
    }
    emit m_session.statusMessage(tr("プリセット「%1」を保存しました").arg(fromUtf8(trimmed)), 4000);
    return {};
}

std::vector<std::string> EffectStackView::presetNames(const std::string& type) const
{
    std::vector<std::string> names;
    for (const auto& p : loadPresets(m_presetFolder, type)) {
        names.push_back(p.name);
    }
    return names;
}

bool EffectStackView::applyPreset(std::size_t index, const std::string& name)
{
    const Clip* c = currentClip();
    if (!c || index >= c->effects.size()) {
        return false;
    }
    const Effect& e = c->effects[index];
    for (const auto& p : loadPresets(m_presetFolder, e.type)) {
        if (p.name == name) {
            const ClipId clipId = c->id;
            const EffectId effectId = e.id;
            return commit(tr("プリセットの適用"), {},
                          [&](Timeline& tl) { return edit::applyEffectPreset(tl, clipId, effectId, p); });
        }
    }
    emit m_session.statusMessage(tr("プリセット「%1」が見つかりません").arg(fromUtf8(name)), 4000);
    return false;
}

bool EffectStackView::deletePreset(const std::string& type, const std::string& name)
{
    const std::string err = model::deletePreset(m_presetFolder, type, name);
    if (!err.empty()) {
        emit m_session.statusMessage(tr("プリセットを削除できませんでした: %1").arg(fromUtf8(err)), 6000);
        return false;
    }
    return true;
}

void EffectStackView::askRename(const EffectId& id)
{
    const auto i = indexOf(id);
    if (!i) {
        return;
    }
    const Effect& e = currentClip()->effects[*i];
    const EffectInfo* info = findEffectInfo(e.type);
    bool ok = false;
    const QString text = QInputDialog::getText(
        window(), tr("名前を変更"), tr("表示名（空欄にすると「%1」に戻ります）").arg(info ? fromUtf8(info->name) : QString()),
        QLineEdit::Normal, fromUtf8(e.name), &ok);
    if (ok) {
        renameEffect(*i, utf8(text));
    }
}

void EffectStackView::askSavePreset(const EffectId& id)
{
    const auto i = indexOf(id);
    if (!i) {
        return;
    }
    const Effect& e = currentClip()->effects[*i];
    bool ok = false;
    const QString name = QInputDialog::getText(window(), tr("プリセットとして保存"), tr("プリセット名"),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    const auto existing = presetNames(e.type);
    if (std::find(existing.begin(), existing.end(), utf8(name)) != existing.end() &&
        QMessageBox::question(window(), tr("プリセットの上書き"),
                              tr("「%1」は既にあります。上書きしますか？").arg(name)) != QMessageBox::Yes) {
        return;
    }
    const QString err = savePreset(*i, utf8(name));
    if (!err.isEmpty()) {
        QMessageBox::warning(window(), tr("プリセットとして保存"), err);
    }
}

void EffectStackView::askDeletePreset(const std::string& type, const std::string& name)
{
    if (QMessageBox::question(window(), tr("プリセットの削除"),
                              tr("プリセット「%1」を削除しますか？この操作は元に戻せません。").arg(fromUtf8(name))) ==
        QMessageBox::Yes) {
        deletePreset(type, name);
    }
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
    m_transition = new TransitionView(session, host);
    v->addWidget(m_lockNote);
    v->addWidget(m_transition);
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
        m_transition->showClip(std::nullopt);
        m_visual->showClip(std::nullopt);
        m_audio->showClip(std::nullopt);
        m_pages->setCurrentIndex(0);
        return;
    }
    const auto group = withLinkedClips(tl, {sel.front()});
    if (group.size() != sel.size()) {
        m_transition->showClip(std::nullopt);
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
        } else if (isVisual(c->kind)) {
            visual = visual ? visual : std::optional<ClipId>(id);
        }
    }
    m_lockNote->setVisible(locked);
    m_transition->showClip(visual);
    m_visual->showClip(visual);
    m_audio->showClip(audio);
    m_pages->setCurrentIndex(visual || audio ? 2 : 0);
}

} // namespace destiny::ui
