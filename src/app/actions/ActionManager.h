#pragma once

#include "theme/Icons.h"

#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

#include <optional>
#include <vector>

class QAction;

namespace destiny::ui {

struct ActionSpec {
    QString id;                    ///< stable id, e.g. "edit.undo" (used for shortcut settings later)
    QString text;                  ///< menu text, may contain '&'
    QList<QKeySequence> shortcuts; ///< first one is shown in menus/tooltips
    std::optional<IconId> icon;
    QString description;           ///< longer explanation for status/tool tip
    /// Empty when the feature works. Otherwise the phase in which it will be
    /// implemented; the action is then created *disabled* so that a placeholder
    /// can never be mistaken for a working feature.
    QString plannedPhase;
    bool checkable = false;
};

/// Owns every user-invokable QAction and indexes it by a stable id.
/// Menus, toolbars and panels look actions up here instead of creating their
/// own, so one command has exactly one QAction (consistent enabled state,
/// shortcut and tooltip everywhere). This is also the future hook for
/// user-configurable shortcuts (Phase 10).
class ActionManager final : public QObject {
    Q_OBJECT

public:
    explicit ActionManager(QObject* parent = nullptr);

    /// Registers a new action. Registering the same id twice is a programming
    /// error: it asserts in debug builds and returns the existing action.
    QAction* add(const ActionSpec& spec);

    /// nullptr if unknown.
    [[nodiscard]] QAction* find(const QString& id) const;
    /// Asserts that the id exists.
    [[nodiscard]] QAction* get(const QString& id) const;

    [[nodiscard]] const std::vector<QAction*>& actions() const noexcept { return m_order; }
    [[nodiscard]] bool isImplemented(const QString& id) const;

    /// "保存 (Ctrl+S)" + planned-phase note. Exposed for tests.
    [[nodiscard]] static QString buildToolTip(const ActionSpec& spec);

    // ---- shortcuts (環境設定) ---------------------------------------------------
    [[nodiscard]] QList<QKeySequence> defaultShortcuts(const QString& id) const;
    /// Changes an action's shortcuts (and its tool tip).
    void setShortcuts(const QString& id, const QList<QKeySequence>& keys);
    /// User overrides by id; actions without an entry get their defaults back.
    void applyShortcutOverrides(const QMap<QString, QList<QKeySequence>>& overrides);
    /// Pretty name for lists: the menu text without '&' and "...".
    [[nodiscard]] QString displayName(const QString& id) const;

private:
    QHash<QString, ActionSpec> m_specs;
    QHash<QString, QAction*> m_byId;
    QHash<QString, bool> m_implemented;
    std::vector<QAction*> m_order;
};

} // namespace destiny::ui
