#pragma once

#include "settings/Preferences.h"

#include <memory>

#include <QMainWindow>

#include <vector>

class QDockWidget;
class QMenu;
class QSettings;

namespace destiny::ui {

class ActionManager;
class AutosaveController;
class AppSession;
class PanelRegistry;

/// Hosts menus, the toolbar, the status bar and one dock per registered
/// panel. It owns no editing logic: panels and actions do the work.
class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    /// settings is used for layout persistence and must outlive the window.
    MainWindow(const PanelRegistry& panels, QSettings& settings, AppSession& session, QWidget* parent = nullptr);
    ~MainWindow() override;

    [[nodiscard]] ActionManager& actions() noexcept { return *m_actions; }
    [[nodiscard]] const std::vector<QDockWidget*>& docks() const noexcept { return m_docks; }
    [[nodiscard]] QDockWidget* dock(const QString& panelId) const;

    void resetLayout();
    /// Asks whether to restore autosaves left by a crashed session (called after start-up).
    void offerRecovery();
    void showPreferences();
    void showLicenses();
    [[nodiscard]] QStringList recentFiles() const;
    void addRecentFile(const QString& path);
    static constexpr int kMaxRecentFiles = 8;
    [[nodiscard]] const Preferences& preferences() const noexcept { return m_prefs; }
    [[nodiscard]] AutosaveController* autosave() const noexcept { return m_autosave; }
    [[nodiscard]] const QString& gpuStatus() const noexcept { return m_gpuStatus; }
    [[nodiscard]] bool gpuActive() const noexcept { return m_gpu != nullptr; }
    void saveLayout();

    // Project file commands (with dialogs). Return false if cancelled/failed.
    bool newProject();
    bool openProject(const QString& path = {});
    bool saveProject();
    bool saveProjectAs();
    /// Asks to save unsaved changes. False = the user cancelled.
    bool maybeSave();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void createDocks(const PanelRegistry& panels);
    void createMenus();
    void createToolBar();
    void createStatusBar();
    void showAboutDialog();
    void updateTitle();

    QSettings& m_settings;
    AppSession& m_session;
    ActionManager* m_actions = nullptr;
    std::vector<QDockWidget*> m_docks;
    bool m_needsDefaultSizes = false;
    Preferences m_prefs;
    AutosaveController* m_autosave = nullptr;
    std::shared_ptr<class GlEffectBackend> m_gpu; ///< while "GPU" is on in the preferences
    QString m_gpuStatus;                           ///< what the GPU check found (preferences dialog)
    void applyGpu(bool enabled);
    QMenu* m_recentMenu = nullptr;
    void rebuildRecentMenu();

    void applyPreferences(const Preferences& prefs);
};

} // namespace destiny::ui
