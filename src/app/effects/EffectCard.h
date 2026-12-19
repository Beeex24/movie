#pragma once

#include "effects/ParamEditors.h"

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QFrame>
#include <QLabel>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QMenu;
class QToolButton;

namespace destiny::ui {

class AppSession;

/// MIME type of an effect card being dragged (payload: the effect id).
inline constexpr const char* kEffectDragMime = "application/x-destiny-effect";

/// What the buttons and menus of a card ask for. The stack view performs
/// the edits (each one undo step) and owns the dialogs.
struct EffectCardActions {
    std::function<void(bool)> setEnabled;
    std::function<void(std::size_t)> moveTo; ///< final index in the chain
    std::function<void()> remove;
    std::function<void()> duplicate;
    std::function<void()> reset;
    std::function<void()> rename;     ///< asks for the name
    std::function<void()> savePreset; ///< asks for the preset name
    std::function<void(const std::string&)> applyPreset;
    std::function<void(const std::string&)> deletePreset;
    std::function<std::vector<std::string>()> presetNames;
    std::function<void(bool)> setCollapsed;
    ParamEditHooks params;
};

/// Drag handle of a card: starts a drag carrying the effect id.
class EffectDragHandle final : public QLabel {
    Q_OBJECT

public:
    EffectDragHandle(model::EffectId effect, QWidget* card, QWidget* parent);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    model::EffectId m_effect;
    QWidget* m_card;
    QPoint m_pressAt;
    bool m_pressed = false;
};

/// One effect of a chain: number, collapse, on/off, name, order buttons,
/// duplicate, delete and a menu (rename, reset, presets), then the
/// parameters generated from the effect's descriptor.
///
/// Object names (tests) start with `<prefix>.<index>`: ".enabled", ".name",
/// ".badge", ".collapse", ".grip", ".up", ".down", ".duplicate", ".remove",
/// ".more" (menu actions ".rename", ".reset", ".savePreset", ".presets",
/// ".preset.<name>"), and ".<param key>" for the parameter editors.
class EffectCard final : public QFrame {
    Q_OBJECT

public:
    EffectCard(AppSession& session, const model::Clip& clip, std::size_t index, const QString& prefix, bool editable,
               bool collapsed, EffectCardActions actions, QWidget* parent);

    [[nodiscard]] const model::EffectId& effectId() const noexcept { return m_effect; }
    [[nodiscard]] bool collapsed() const noexcept { return m_collapsed; }
    void setCollapsed(bool collapsed);
    /// Shows the values of `effect` (evaluated at the playhead).
    void showValues(const model::Effect& effect);
    /// The "…" menu (built when opened; exposed for tests).
    [[nodiscard]] QMenu* menu() const noexcept { return m_menu; }
    void populateMenu();

private:
    model::EffectId m_effect;
    std::string m_type;
    QString m_base;
    bool m_editable = false;
    bool m_collapsed = false;
    EffectCardActions m_actions;

    QCheckBox* m_enabled = nullptr;
    QLabel* m_name = nullptr;
    QToolButton* m_collapse = nullptr;
    QWidget* m_body = nullptr;
    QMenu* m_menu = nullptr;
    std::vector<ParamEditor*> m_editors;
};

} // namespace destiny::ui
