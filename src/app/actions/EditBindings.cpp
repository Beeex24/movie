#include "EditBindings.h"

#include "ActionManager.h"
#include "AppActions.h"
#include "AppSession.h"
#include "media/Paths.h"
#include "playback/PlaybackController.h"
#include "theme/Icons.h"
#include "keyframes/KeyframeButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QAction>
#include <QCoreApplication>

#include <optional>
#include <vector>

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
    // Keyframes.
    auto jumpKey = [&session, &tc](bool forward) {
        const auto& tl = session.timeline();
        std::vector<model::ClipId> clips = tc.selection();
        if (clips.empty()) { // nothing selected: every clip
            for (const auto& t : tl.tracks) {
                for (const auto& c : t.clips) {
                    clips.push_back(c.id);
                }
            }
        }
        std::optional<std::int64_t> best;
        for (const auto& id : clips) {
            if (const model::Clip* c = tl.findClip(id)) {
                if (const auto f = adjacentKeyframe(*c, tc.playhead(), forward)) {
                    if (!best || (forward ? *f < *best : *f > *best)) {
                        best = f;
                    }
                }
            }
        }
        if (best) {
            tc.setPlayhead(*best);
        } else {
            emit session.statusMessage(forward ? tr("この先にキーフレームはありません") : tr("この前にキーフレームはありません"),
                                       2500);
        }
    };
    on(KeyframePrev, [jumpKey] { jumpKey(false); });
    on(KeyframeNext, [jumpKey] { jumpKey(true); });
    on(KeyframeAdd, [&session, &tc] {
        const model::Clip* target = nullptr;
        for (const auto& id : tc.selection()) {
            if (const model::Clip* c = session.timeline().findClip(id); c && c->kind != model::ClipKind::Audio) {
                target = c;
                break;
            }
        }
        if (!target) {
            emit session.statusMessage(tr("中間点を追加するオブジェクトを選択してください"), 3000);
            return;
        }
        const std::int64_t playhead = tc.playhead();
        if (playhead < target->start || playhead >= target->end()) {
            emit session.statusMessage(tr("再生ヘッドをオブジェクトの範囲に置いてください"), 3000);
            return;
        }
        const model::ClipId id = target->id;
        const std::int64_t local = playhead - target->start;
        if (const model::Animation* a = model::animationOf(*target, model::param::kX); a && a->find(local)) {
            emit session.statusMessage(tr("この位置にはすでに位置のキーフレームがあります"), 3000);
            return;
        }
        const double x = model::valueAt(*target, model::param::kX, static_cast<double>(local));
        session.editTimeline(tr("中間点の追加"), [&](model::Timeline& tl) {
            const model::Clip* cur = tl.findClip(id);
            if (cur && model::animationOf(*cur, model::param::kX)) {
                return model::edit::setValueAt(tl, id, model::param::kX, local, x);
            }
            return model::edit::setKeyframe(tl, id, model::param::kX,
                                            model::Keyframe{local, x, model::Interpolation::Linear});
        });
    });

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
