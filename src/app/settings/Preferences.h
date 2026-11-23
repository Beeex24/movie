#pragma once

#include <QKeySequence>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

class QSettings;

namespace destiny::ui {

/// User preferences (環境設定), stored in QSettings under "preferences/".
struct Preferences {
    int autosaveMinutes = 3;  ///< 0 = off
    int backupCount = 5;      ///< generations kept when saving; 0 = off
    /// Shortcuts changed by the user, by action id. Missing = the default;
    /// an empty list = no shortcut.
    QMap<QString, QList<QKeySequence>> shortcuts;

    static constexpr int kMaxAutosaveMinutes = 60;
    static constexpr int kMaxBackups = 50;

    [[nodiscard]] static Preferences load(const QSettings& settings);
    void save(QSettings& settings) const;
    friend bool operator==(const Preferences&, const Preferences&) = default;
};

/// Key sequences used by more than one action: key text -> action ids.
[[nodiscard]] QMap<QString, QStringList> findShortcutConflicts(const QMap<QString, QList<QKeySequence>>& effective);

} // namespace destiny::ui
