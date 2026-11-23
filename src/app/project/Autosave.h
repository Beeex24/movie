#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>

#include <memory>
#include <vector>

class QLockFile;
class QTimer;

namespace destiny::ui {

class AppSession;

/// An autosave left behind by a session that did not end normally.
struct RecoveryEntry {
    QString autosaveFile; ///< the project copy (.destiny)
    QString metaFile;     ///< "<key>.json": original path and time
    QString lockFile;
    QString originalPath; ///< empty: the project had never been saved
    QString name;         ///< for display
    QDateTime savedAt;
};

/// Periodically writes the unsaved project to "<folder>/<session key>.destiny"
/// (the project file itself is never touched). A lock file marks the session
/// as alive; when the app exits normally, or the project is saved/closed,
/// the autosave is deleted. Whatever remains on the next start comes from a
/// session that crashed and can be recovered.
class AutosaveController final : public QObject {
    Q_OBJECT

public:
    AutosaveController(AppSession& session, QString folder, QObject* parent = nullptr);
    ~AutosaveController() override; ///< normal end: removes this session's autosave

    /// 0 disables autosave.
    void setIntervalMinutes(int minutes);
    [[nodiscard]] int intervalMinutes() const noexcept { return m_minutes; }

    /// Writes now if something changed since the last autosave. Returns false
    /// on a write error (also reported on the status bar).
    bool autosaveNow();
    /// Deletes this session's autosave (after a save, new project, ...).
    void discard();
    [[nodiscard]] QString autosaveFile() const;
    [[nodiscard]] bool hasPendingChanges() const noexcept { return m_dirty; }

    /// Autosaves of sessions that are not running any more, newest first.
    [[nodiscard]] static std::vector<RecoveryEntry> findRecoverable(const QString& folder);
    /// Deletes a recovery entry's files.
    static void removeEntry(const RecoveryEntry& entry);
    /// Default folder: <app data>/autosave.
    [[nodiscard]] static QString defaultFolder();

private:
    void onHistoryChanged();

    AppSession& m_session;
    QString m_folder;
    QString m_key;
    std::unique_ptr<QLockFile> m_lock;
    QTimer* m_timer = nullptr;
    int m_minutes = 0;
    bool m_dirty = false;
};

} // namespace destiny::ui
