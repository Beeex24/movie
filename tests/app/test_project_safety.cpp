#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "media/Paths.h"
#include "project/Autosave.h"
#include "settings/Preferences.h"
#include "settings/PreferencesDialog.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Backup.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;

namespace {

void copyAs(const QString& from, const QString& to)
{
    QFile::remove(to);
    REQUIRE(QFile::copy(from, to));
}

} // namespace

TEST_CASE("autosave: writes changes, never the project file, and is recoverable after a crash", "[safety]")
{
    QTemporaryDir dir;
    const QString folder = dir.filePath(QStringLiteral("autosave"));
    AppSession s;
    AutosaveController autosave(s, folder);
    const QString project = dir.filePath(QStringLiteral("作品.destiny"));
    REQUIRE(s.saveProject(project).isEmpty());
    const qint64 savedSize = QFileInfo(project).size();

    CHECK(autosave.autosaveNow()); // nothing changed: nothing written
    CHECK_FALSE(QFileInfo::exists(autosave.autosaveFile()));

    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    CHECK(autosave.hasPendingChanges());
    REQUIRE(autosave.autosaveNow());
    CHECK(QFileInfo::exists(autosave.autosaveFile()));
    CHECK_FALSE(autosave.hasPendingChanges());
    CHECK(QFileInfo(project).size() == savedSize); // the real file is untouched

    // While this session runs (lock held) its autosave is not offered.
    CHECK(AutosaveController::findRecoverable(folder).empty());

    // A crashed session leaves files without a live lock.
    const QString base = QFileInfo(autosave.autosaveFile()).completeBaseName();
    copyAs(autosave.autosaveFile(), QDir(folder).filePath(QStringLiteral("session-crashed.destiny")));
    copyAs(QDir(folder).filePath(base + QStringLiteral(".json")), QDir(folder).filePath(QStringLiteral("session-crashed.json")));
    const auto entries = AutosaveController::findRecoverable(folder);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].originalPath == QFileInfo(project).absoluteFilePath());
    CHECK(entries[0].name == QStringLiteral("作品"));
    CHECK(entries[0].savedAt.isValid());

    // Recovering gives the unsaved state, still pointing at the original file.
    AppSession other;
    REQUIRE(other.openRecovered(entries[0].autosaveFile, entries[0].originalPath).isEmpty());
    CHECK(other.isModified());
    CHECK(other.projectPath() == QFileInfo(project).absoluteFilePath());
    CHECK(other.timeline().tracks[0].clips.size() == 1);
    AutosaveController::removeEntry(entries[0]);
    CHECK(AutosaveController::findRecoverable(folder).empty());

    // Saving makes the autosave obsolete.
    REQUIRE(s.saveProject(project).isEmpty());
    CHECK_FALSE(QFileInfo::exists(autosave.autosaveFile()));

    // An untitled project is recoverable too.
    AppSession untitled;
    AutosaveController a2(untitled, folder);
    REQUIRE(untitled.timelineController().addTextClip(untitled.timeline().tracks[0].id, 0));
    REQUIRE(a2.autosaveNow());
    copyAs(a2.autosaveFile(), QDir(folder).filePath(QStringLiteral("session-x.destiny")));
    copyAs(QDir(folder).filePath(QFileInfo(a2.autosaveFile()).completeBaseName() + QStringLiteral(".json")),
           QDir(folder).filePath(QStringLiteral("session-x.json")));
    const auto e2 = AutosaveController::findRecoverable(folder);
    REQUIRE(e2.size() == 1);
    CHECK(e2[0].originalPath.isEmpty());
    AppSession restored;
    REQUIRE(restored.openRecovered(e2[0].autosaveFile, e2[0].originalPath).isEmpty());
    CHECK(restored.projectPath().isEmpty());
    CHECK(restored.isModified());
}

TEST_CASE("saving keeps backups of the previous file", "[safety]")
{
    QTemporaryDir dir;
    AppSession s;
    const QString project = dir.filePath(QStringLiteral("p.destiny"));
    s.setBackupCount(2);
    REQUIRE(s.saveProject(project).isEmpty()); // new file: nothing to back up
    const auto folder = model::backupFolderFor(toFsPath(project));
    CHECK(model::listBackups(toFsPath(project), folder).empty());
    for (int i = 0; i < 3; ++i) {
        REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, i * 1000));
        REQUIRE(s.saveProject(project).isEmpty());
    }
    const auto backups = model::listBackups(toFsPath(project), folder);
    CHECK(backups.size() == 2);
    // The newest backup is the state before the last save (2 clips).
    AppSession check;
    REQUIRE(check.openProject(toQString(backups[0])).isEmpty());
    CHECK(check.timeline().tracks[0].clips.size() == 2);

    s.setBackupCount(0);
    REQUIRE(s.saveProject(project).isEmpty());
    CHECK(model::listBackups(toFsPath(project), folder).size() == 2);
}

TEST_CASE("preferences: stored, shortcuts applied, conflicts blocked", "[safety]")
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("p.ini")), QSettings::IniFormat);
    Preferences p;
    p.autosaveMinutes = 7;
    p.backupCount = 0;
    p.shortcuts.insert(action_ids::FileExport, {QKeySequence(QStringLiteral("Ctrl+Shift+E"))});
    p.shortcuts.insert(action_ids::EditSplit, {}); // no shortcut at all
    p.save(settings);
    const Preferences loaded = Preferences::load(settings);
    CHECK(loaded == p);

    ActionManager actions;
    registerAppActions(actions);
    const auto defaultSplit = actions.defaultShortcuts(action_ids::EditSplit);
    REQUIRE_FALSE(defaultSplit.isEmpty());
    actions.applyShortcutOverrides(loaded.shortcuts);
    CHECK(actions.get(action_ids::FileExport)->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+E")));
    CHECK(actions.get(action_ids::EditSplit)->shortcuts().isEmpty());
    CHECK(actions.get(action_ids::FileExport)->toolTip().contains(QStringLiteral("Shift")));
    actions.applyShortcutOverrides({});
    CHECK(actions.get(action_ids::EditSplit)->shortcuts() == defaultSplit);
    CHECK(actions.displayName(action_ids::FileExport) == QStringLiteral("動画を書き出し"));

    // The defaults themselves never conflict.
    QMap<QString, QList<QKeySequence>> defaults;
    for (QAction* a : actions.actions()) {
        defaults.insert(a->objectName(), actions.defaultShortcuts(a->objectName()));
    }
    CHECK(findShortcutConflicts(defaults).isEmpty());

    PreferencesDialog dialog(Preferences{}, actions);
    auto* ok = dialog.findChild<QPushButton*>(QStringLiteral("pref.ok"));
    REQUIRE(ok);
    dialog.assignShortcut(action_ids::FileNew, QKeySequence(QStringLiteral("Ctrl+S"))); // = 保存
    CHECK(dialog.hasConflicts());
    CHECK_FALSE(ok->isEnabled());
    dialog.assignShortcut(action_ids::FileNew, QKeySequence(QStringLiteral("Ctrl+Alt+N")));
    CHECK_FALSE(dialog.hasConflicts());
    CHECK(ok->isEnabled());
    const Preferences edited = dialog.preferences();
    REQUIRE(edited.shortcuts.size() == 1); // only what differs from the defaults
    CHECK(edited.shortcuts.value(action_ids::FileNew).front() == QKeySequence(QStringLiteral("Ctrl+Alt+N")));
}
