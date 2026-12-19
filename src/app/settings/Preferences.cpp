#include "Preferences.h"

#include <QSettings>
#include <QStringList>

#include <algorithm>

namespace destiny::ui {

Preferences Preferences::load(const QSettings& s)
{
    Preferences p;
    p.autosaveMinutes = std::clamp(s.value(QStringLiteral("preferences/autosaveMinutes"), p.autosaveMinutes).toInt(), 0,
                                   kMaxAutosaveMinutes);
    p.backupCount = std::clamp(s.value(QStringLiteral("preferences/backupCount"), p.backupCount).toInt(), 0, kMaxBackups);
    p.previewQuality = std::clamp(s.value(QStringLiteral("preferences/previewQuality"), p.previewQuality).toInt(), 0, 2);
    p.effectCacheMB =
        std::clamp(s.value(QStringLiteral("preferences/effectCacheMB"), p.effectCacheMB).toInt(), 0, kMaxEffectCacheMB);
    p.gpuEffects = s.value(QStringLiteral("preferences/gpuEffects"), p.gpuEffects).toBool();
    const QString prefix = QStringLiteral("preferences/shortcuts/");
    for (const QString& key : s.allKeys()) {
        if (!key.startsWith(prefix)) {
            continue;
        }
        QList<QKeySequence> keys;
        for (const QString& text : s.value(key).toStringList()) {
            const QKeySequence seq = QKeySequence::fromString(text, QKeySequence::PortableText);
            if (!seq.isEmpty()) {
                keys << seq;
            }
        }
        p.shortcuts.insert(key.mid(prefix.size()), keys);
    }
    return p;
}

void Preferences::save(QSettings& s) const
{
    s.setValue(QStringLiteral("preferences/autosaveMinutes"), autosaveMinutes);
    s.setValue(QStringLiteral("preferences/backupCount"), backupCount);
    s.setValue(QStringLiteral("preferences/previewQuality"), previewQuality);
    s.setValue(QStringLiteral("preferences/effectCacheMB"), effectCacheMB);
    s.setValue(QStringLiteral("preferences/gpuEffects"), gpuEffects);
    s.remove(QStringLiteral("preferences/shortcuts"));
    for (auto it = shortcuts.cbegin(); it != shortcuts.cend(); ++it) {
        QStringList texts;
        for (const QKeySequence& k : it.value()) {
            texts << k.toString(QKeySequence::PortableText);
        }
        // An empty list is stored too: "no shortcut" differs from "default".
        s.setValue(QStringLiteral("preferences/shortcuts/") + it.key(), texts);
    }
}

QMap<QString, QStringList> findShortcutConflicts(const QMap<QString, QList<QKeySequence>>& effective)
{
    QMap<QString, QStringList> byKey;
    for (auto it = effective.cbegin(); it != effective.cend(); ++it) {
        for (const QKeySequence& k : it.value()) {
            if (!k.isEmpty()) {
                byKey[k.toString(QKeySequence::PortableText)] << it.key();
            }
        }
    }
    QMap<QString, QStringList> conflicts;
    for (auto it = byKey.cbegin(); it != byKey.cend(); ++it) {
        if (it.value().size() > 1) {
            conflicts.insert(it.key(), it.value());
        }
    }
    return conflicts;
}

} // namespace destiny::ui
