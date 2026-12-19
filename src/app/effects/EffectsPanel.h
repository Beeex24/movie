#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/TimelineEdit.h"
#endif

#include <QWidget>

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QLabel;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace destiny::ui {

class AppSession;
class EffectCard;
class TransitionView;
class EffectDropArea;
struct EffectCardActions;

/// Final index of an effect moved from `from` to the gap `slot` (0 = before
/// the first card, n = after the last one).
[[nodiscard]] std::size_t indexForDropSlot(std::size_t from, std::size_t slot) noexcept;

/// Default folder of effect presets: <AppData>/presets/effects.
[[nodiscard]] std::filesystem::path defaultEffectPresetFolder();

/// The ordered effect chain of one clip. Add (category menu or the search
/// browser), enable, collapse, rename, duplicate, delete, reorder (buttons
/// or drag & drop), edit parameters, reset, save and apply presets. Every
/// change of the project is one undo step; repeated changes of one value in
/// a row merge into one step.
///
/// Object names (tests): "<prefix>.add" (menu: "<prefix>.add.browse",
/// "<prefix>.add.<type>"), "<prefix>.cards" (drop area) and the card names
/// documented in EffectCard.h.
class EffectStackView final : public QWidget {
    Q_OBJECT

public:
    EffectStackView(AppSession& session, QString prefix, QString title, QWidget* parent = nullptr);

    void showClip(std::optional<model::ClipId> clip);
    [[nodiscard]] std::optional<model::ClipId> clip() const { return m_clip; }
    /// Rebuilds the cards when the chain's structure changed, otherwise only
    /// updates the values (so a box being edited keeps its focus).
    void refresh();

    [[nodiscard]] std::vector<EffectCard*> cards() const { return m_cards; }

    // Operations behind the buttons and dialogs (also used by tests). The
    // index is the position in the chain. Failures are reported on the
    // status bar like every refused edit.
    bool addEffect(const std::string& type);
    bool renameEffect(std::size_t index, const std::string& name);
    /// Empty on success, otherwise the reason.
    QString savePreset(std::size_t index, const std::string& name, const std::string& description = {});
    bool applyPreset(std::size_t index, const std::string& name);
    bool deletePreset(const std::string& type, const std::string& name);
    [[nodiscard]] std::vector<std::string> presetNames(const std::string& type) const;
    /// Drop of the dragged effect `id` into the gap `slot`.
    bool dropEffect(const model::EffectId& id, std::size_t slot);

    void setPresetFolder(std::filesystem::path folder) { m_presetFolder = std::move(folder); }
    [[nodiscard]] const std::filesystem::path& presetFolder() const { return m_presetFolder; }

    /// Opens the search browser and adds the chosen effect.
    void openBrowser();

private:
    [[nodiscard]] const model::Clip* currentClip() const;
    [[nodiscard]] bool editable() const;
    void rebuild(const model::Clip& clip);
    void buildAddMenu(const model::Clip& clip);
    [[nodiscard]] EffectCardActions actionsFor(const model::ClipId& clip, const model::EffectId& effect,
                                                      const std::string& type);
    bool commit(const QString& label, const std::string& mergeKey,
                const std::function<model::EditResult(model::Timeline&)>& fn);
    [[nodiscard]] std::optional<std::size_t> indexOf(const model::EffectId& id) const;
    void askRename(const model::EffectId& id);
    void askSavePreset(const model::EffectId& id);
    void askDeletePreset(const std::string& type, const std::string& name);

    AppSession& m_session;
    QString m_prefix;
    std::optional<model::ClipId> m_clip;
    std::string m_signature; ///< structure of the shown chain (ids, types, clip kind, lock)
    std::set<std::string> m_collapsed; ///< effect ids shown collapsed (view state, not saved)
    std::filesystem::path m_presetFolder;

    QLabel* m_title = nullptr;
    QToolButton* m_add = nullptr;
    QLabel* m_empty = nullptr;
    EffectDropArea* m_cardsHost = nullptr;
    QVBoxLayout* m_cardsLayout = nullptr;
    std::vector<EffectCard*> m_cards;
    std::optional<model::ClipId> m_menuClip; ///< clip the add menu was built for
};

/// "エフェクト" panel: the effect chains of the selected object. A video
/// with its linked audio shows both chains (visual and audio effects).
class EffectsPanel final : public QWidget {
    Q_OBJECT

public:
    explicit EffectsPanel(AppSession& session, QWidget* parent = nullptr);

    [[nodiscard]] EffectStackView* visualStack() const { return m_visual; }
    [[nodiscard]] EffectStackView* audioStack() const { return m_audio; }
    [[nodiscard]] TransitionView* transitionView() const { return m_transition; }

private:
    void reload();

    AppSession& m_session;
    QStackedWidget* m_pages = nullptr;
    QLabel* m_multiLabel = nullptr;
    QLabel* m_lockNote = nullptr;
    EffectStackView* m_visual = nullptr;
    EffectStackView* m_audio = nullptr;
    TransitionView* m_transition = nullptr;
};

} // namespace destiny::ui
