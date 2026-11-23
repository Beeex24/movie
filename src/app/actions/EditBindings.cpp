#include "EditBindings.h"

#include "ActionManager.h"
#include "AppActions.h"
#include "AppSession.h"
#include "media/Paths.h"
#include "playback/PlaybackController.h"
#include "theme/Icons.h"
#include "timeline/TimelineController.h"

#include <QAction>
#include <QCoreApplication>

namespace destiny::ui {

namespace {
QString tr(const char* s)
{
    return QCoreApplication::translate("EditBindings", s);
}
} // namespace

void bindEditActions(ActionManager& actions, AppSession& session)
{
    using namespace action_ids;
    TimelineController& tc = session.timelineController();
    QObject* ctx = &session;

    auto on = [&](const QString& id, auto&& fn) {
        QObject::connect(actions.get(id), &QAction::triggered, ctx, std::forward<decltype(fn)>(fn));
    };
    on(EditUndo, [&session] { session.undo(); });
    on(EditRedo, [&session] { session.redo(); });
    on(EditCut, [&tc] { tc.cutSelection(); });
    on(EditCopy, [&tc] { tc.copySelection(); });
    on(EditPaste, [&tc] { tc.paste(); });
    on(EditDelete, [&tc] { tc.deleteSelection(); });
    on(EditSplit, [&tc] { tc.splitAtPlayhead(); });
    on(PlaybackPrevFrame, [&tc] { tc.stepFrames(-1); });
    on(PlaybackNextFrame, [&tc] { tc.stepFrames(1); });
    PlaybackController& pb = session.playback();
    on(PlaybackPlayPause, [&pb] { pb.togglePlay(); });
    on(PlaybackStop, [&pb] { pb.stop(); });
    QAction* play = actions.get(PlaybackPlayPause);
    QObject::connect(&pb, &PlaybackController::playingChanged, play, [play](bool playing) {
        play->setIcon(makeIcon(playing ? IconId::Pause : IconId::Play));
        play->setToolTip(playing ? tr("一時停止 (Space)") : tr("再生 (Space)"));
    });

    QAction* snap = actions.get(TimelineSnap);
    snap->setChecked(tc.snapEnabled());
    QObject::connect(snap, &QAction::toggled, ctx, [&tc](bool checked) { tc.setSnapEnabled(checked); });
    QObject::connect(&tc, &TimelineController::snapChanged, snap, &QAction::setChecked);

    // Enabled state and labels.
    QAction* undo = actions.get(EditUndo);
    QAction* redo = actions.get(EditRedo);
    const QString undoBase = undo->text();
    const QString redoBase = redo->text();
    auto refreshHistory = [&session, undo, redo, undoBase, redoBase] {
        auto& h = session.history();
        undo->setEnabled(h.canUndo());
        redo->setEnabled(h.canRedo());
        undo->setText(h.canUndo() ? tr("元に戻す：%1(&U)").arg(fromUtf8(h.undoLabel())) : undoBase);
        redo->setText(h.canRedo() ? tr("やり直し：%1(&R)").arg(fromUtf8(h.redoLabel())) : redoBase);
    };
    QObject::connect(&session, &AppSession::historyChanged, undo, refreshHistory);

    QAction* cut = actions.get(EditCut);
    QAction* copy = actions.get(EditCopy);
    QAction* del = actions.get(EditDelete);
    QAction* paste = actions.get(EditPaste);
    auto refreshSelection = [&tc, cut, copy, del, paste] {
        const bool any = !tc.selection().empty();
        cut->setEnabled(any);
        copy->setEnabled(any);
        del->setEnabled(any);
        paste->setEnabled(tc.hasClipboard());
    };
    QObject::connect(&tc, &TimelineController::selectionChanged, cut, refreshSelection);
    QObject::connect(copy, &QAction::triggered, paste, refreshSelection);
    QObject::connect(cut, &QAction::triggered, paste, refreshSelection);
    QObject::connect(&session, &AppSession::projectReplaced, paste, refreshSelection);

    refreshHistory();
    refreshSelection();
}

} // namespace destiny::ui
