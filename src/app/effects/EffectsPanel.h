#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/TimelineEdit.h"
#endif

#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace destiny::ui {

class AppSession;

/// The ordered effect stack of one clip: add (menu by category), enable,
/// reorder, remove and edit parameters. Every change is one undo step;
/// repeated changes of one parameter in a row merge into one step.
///
/// Controls are named "<prefix>.add", "<prefix>.<index>.enabled",
/// ".up", ".down", ".remove" and "<prefix>.<index>.<param key>" (tests).
class EffectStackView final : public QWidget {
    Q_OBJECT

public:
    EffectStackView(AppSession& session, QString prefix, QString title, QWidget* parent = nullptr);

    void showClip(std::optional<model::ClipId> clip);
    [[nodiscard]] std::optional<model::ClipId> clip() const { return m_clip; }
    /// Rebuilds the cards when the stack's structure changed, otherwise only
    /// updates the values (so a box being edited keeps its focus).
    void refresh();

private:
    struct Card {
        model::EffectId id;
        QCheckBox* enabled = nullptr;
        std::map<std::string, QDoubleSpinBox*> numbers;
        std::map<std::string, QCheckBox*> flags;
    };

    [[nodiscard]] const model::Clip* currentClip() const;
    [[nodiscard]] bool editable() const;
    void rebuild(const model::Clip& clip);
    QWidget* buildCard(const model::Clip& clip, std::size_t index);
    void buildAddMenu(const model::Clip& clip);
    void commit(const QString& label, const std::string& mergeKey,
                const std::function<model::EditResult(model::Timeline&)>& fn);

    AppSession& m_session;
    QString m_prefix;
    std::optional<model::ClipId> m_clip;
    std::string m_signature; ///< structure of the shown stack (ids, types, clip kind, lock)

    QLabel* m_title = nullptr;
    QToolButton* m_add = nullptr;
    QLabel* m_empty = nullptr;
    QVBoxLayout* m_cardsLayout = nullptr;
    QWidget* m_cardsHost = nullptr;
    std::vector<Card> m_cards;
    std::optional<model::ClipId> m_menuClip; ///< clip the add menu was built for
};

/// "エフェクト" panel: the effect stacks of the selected object. A video
/// with its linked audio shows both stacks (visual and audio effects).
class EffectsPanel final : public QWidget {
    Q_OBJECT

public:
    explicit EffectsPanel(AppSession& session, QWidget* parent = nullptr);

    [[nodiscard]] EffectStackView* visualStack() const { return m_visual; }
    [[nodiscard]] EffectStackView* audioStack() const { return m_audio; }

private:
    void reload();

    AppSession& m_session;
    QStackedWidget* m_pages = nullptr;
    QLabel* m_multiLabel = nullptr;
    QLabel* m_lockNote = nullptr;
    EffectStackView* m_visual = nullptr;
    EffectStackView* m_audio = nullptr;
};

} // namespace destiny::ui
