#pragma once

#include "Preferences.h"

#include <QDialog>

class QKeySequenceEdit;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace destiny::ui {

class ActionManager;

/// 環境設定: autosave, backups and keyboard shortcuts.
/// Shortcuts that would be used twice are shown in red and OK stays
/// disabled until the conflict is resolved. Controls are named "pref.<name>".
class PreferencesDialog final : public QDialog {
    Q_OBJECT

public:
    /// `gpuStatus`: what the GPU check found (shown under the GPU option).
    PreferencesDialog(const Preferences& current, const ActionManager& actions, QWidget* parent = nullptr,
                      const QString& gpuStatus = {});

    /// The edited preferences (only changed shortcuts are stored as overrides).
    [[nodiscard]] Preferences preferences() const;

    /// Sets the shortcut of an action as if typed in the editor (tests).
    void assignShortcut(const QString& actionId, const QKeySequence& key);
    [[nodiscard]] bool hasConflicts() const;

private:
    QWidget* buildGeneralPage();
    QWidget* buildShortcutPage();
    QWidget* buildRenderPage(const QString& gpuStatus);
    void refreshShortcuts();
    [[nodiscard]] QString selectedId() const;

    const ActionManager& m_actions;
    Preferences m_prefs;
    QMap<QString, QList<QKeySequence>> m_effective; ///< every action's current shortcuts

    QSpinBox* m_autosave = nullptr;
    QSpinBox* m_backups = nullptr;
    QComboBox* m_quality = nullptr;
    QSpinBox* m_cache = nullptr;
    QCheckBox* m_gpu = nullptr;
    QTreeWidget* m_tree = nullptr;
    QKeySequenceEdit* m_keyEdit = nullptr;
    QLabel* m_conflictLabel = nullptr;
    QPushButton* m_ok = nullptr;
};

} // namespace destiny::ui
