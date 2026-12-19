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
    /// 0 = like the export, 1 = lighter while playing, 2 = always lighter.
    int previewQuality = 1;
    int effectCacheMB = 256;  ///< preview effect results kept; 0 = off
    bool gpuEffects = false;  ///< experimental: OpenGL for effects that have a GPU version
    /// Shortcuts changed by the user, by action id. Missing = the default;
    /// an empty list = no shortcut.
    QMap<QString, QList<QKeySequence>> shortcuts;

    static constexpr int kMaxAutosaveMinutes = 60;
    static constexpr int kMaxBackups = 50;
    static constexpr int kMaxEffectCacheMB = 4096;

    [[nodiscard]] static Preferences load(const QSettings& settings);
    void save(QSettings& settings) const;
    friend bool operator==(const Preferences&, const Preferences&) = default;
};

/// Key sequences used by more than one action: key text -> action ids.
[[nodiscard]] QMap<QString, QStringList> findShortcutConflicts(const QMap<QString, QList<QKeySequence>>& effective);

} // namespace destiny::ui
