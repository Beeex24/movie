#pragma once

#include <QString>

namespace destiny::ui {

class ActionManager;

/// Stable action ids. Never rename once released: they will be stored in
/// the user's shortcut settings.
namespace action_ids {
inline const QString FileNew = QStringLiteral("file.new");
inline const QString FileOpen = QStringLiteral("file.open");
inline const QString FileSave = QStringLiteral("file.save");
inline const QString FileSaveAs = QStringLiteral("file.saveAs");
inline const QString FileExport = QStringLiteral("file.export");
inline const QString FileQuit = QStringLiteral("file.quit");
inline const QString FileSettings = QStringLiteral("file.projectSettings");

inline const QString EditUndo = QStringLiteral("edit.undo");
inline const QString EditRedo = QStringLiteral("edit.redo");
inline const QString EditCut = QStringLiteral("edit.cut");
inline const QString EditCopy = QStringLiteral("edit.copy");
inline const QString EditPaste = QStringLiteral("edit.paste");
inline const QString EditDelete = QStringLiteral("edit.delete");
inline const QString EditSplit = QStringLiteral("edit.split");
inline const QString EditPreferences = QStringLiteral("edit.preferences");

inline const QString MediaImport = QStringLiteral("media.import");

inline const QString TimelineZoomIn = QStringLiteral("timeline.zoomIn");
inline const QString TimelineZoomOut = QStringLiteral("timeline.zoomOut");
inline const QString TimelineSnap = QStringLiteral("timeline.snap");

inline const QString PlaybackPlayPause = QStringLiteral("playback.playPause");
inline const QString PlaybackStop = QStringLiteral("playback.stop");
inline const QString PlaybackPrevFrame = QStringLiteral("playback.prevFrame");
inline const QString PlaybackNextFrame = QStringLiteral("playback.nextFrame");

inline const QString KeyframeAdd = QStringLiteral("keyframe.addPosition");
inline const QString KeyframePrev = QStringLiteral("keyframe.prev");
inline const QString KeyframeNext = QStringLiteral("keyframe.next");

inline const QString ViewResetLayout = QStringLiteral("view.resetLayout");
inline const QString HelpAbout = QStringLiteral("help.about");
inline const QString HelpLicenses = QStringLiteral("help.licenses");
inline const QString HelpLogFolder = QStringLiteral("help.logFolder");
} // namespace action_ids

/// Registers every application-level action.
void registerAppActions(ActionManager& manager);

} // namespace destiny::ui
