#include "../media/TestMedia.h"

#include "AppSession.h"
#include "MainWindow.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "actions/EditBindings.h"
#include "media/MediaImportController.h"
#include "media/MediaLibraryModel.h"
#include "media/Paths.h"
#include "panels/PanelRegistry.h"
#include "timeline/TimelineCanvas.h"
#include "timeline/TimelineController.h"
#include "timeline/TimelineGeometry.h"
#include "timeline/TimelinePanel.h"

#include <QAction>
#include <QApplication>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QMimeData>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>
#include <QWheelEvent>

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

bool waitForImports(MediaImportController& importer, int timeoutMs = 30000)
{
    QElapsedTimer timer;
    timer.start();
    while (importer.pendingJobs() > 0 && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QApplication::processEvents();
    return importer.pendingJobs() == 0;
}

model::AssetId importOne(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitForImports(s.importer()));
    for (const auto& a : s.library().assets()) {
        if (a.displayName() == name) {
            return a.id;
        }
    }
    FAIL("asset not imported");
    return {};
}

const model::TrackId& track(AppSession& s, std::size_t i)
{
    return s.timeline().tracks[i].id;
}

void mouse(QWidget& w, QEvent::Type type, QPoint pos, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    const Qt::MouseButtons buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent e(type, QPointF(pos), w.mapToGlobal(QPointF(pos)), Qt::LeftButton, buttons, mods);
    QApplication::sendEvent(&w, &e);
}

void drag(QWidget& w, QPoint from, QPoint to)
{
    mouse(w, QEvent::MouseButtonPress, from);
    const QPoint mid = (from + to) / 2;
    mouse(w, QEvent::MouseMove, mid);
    mouse(w, QEvent::MouseMove, to);
    mouse(w, QEvent::MouseButtonRelease, to);
}

} // namespace

TEST_CASE("timeline geometry", "[timeline-ui]")
{
    TimelineGeometry g;
    g.pixelsPerFrame = 2.0;
    g.scrollX = 100;
    CHECK(g.frameToX(0) == TimelineGeometry::kHeaderWidth - 100);
    CHECK(g.xToFrame(g.frameToX(75)) == 75);
    CHECK(g.xToFrame(g.frameToX(75) + 1.9) == 75);
    CHECK(g.xToFrameBoundary(g.frameToX(75) + 1.2) == 76);

    const auto tl = model::defaultTimeline();
    CHECK(g.trackTop(tl, 0) == TimelineGeometry::kRulerHeight);
    CHECK(g.trackAt(tl, TimelineGeometry::kRulerHeight + 1) == 0u);
    CHECK(g.trackAt(tl, TimelineGeometry::kRulerHeight + TimelineGeometry::kVideoTrackHeight) == 1u);
    CHECK_FALSE(g.trackAt(tl, 5));
    CHECK(g.contentHeight(tl) == 2 * TimelineGeometry::kVideoTrackHeight + 2 * TimelineGeometry::kAudioTrackHeight);

    // Zoom keeps the frame under the anchor in place.
    const double anchor = 600;
    const auto before = g.xToFrame(anchor);
    g.zoomAround(3.0, anchor);
    CHECK(std::llabs(g.xToFrame(anchor) - before) <= 1);
    g.zoomAround(1e9, anchor);
    CHECK(g.pixelsPerFrame == TimelineGeometry::kMaxPixelsPerFrame);

    g.pixelsPerFrame = 4;
    CHECK(g.majorTickFrames(FrameRate::fps30()) == 30); // 1 s = 120 px
    g.pixelsPerFrame = 0.05;
    CHECK(g.majorTickFrames(FrameRate::fps30()) % 30 == 0);
}

TEST_CASE("placing media creates linked video+audio clips and is undoable", "[timeline-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession s;
    auto& tc = s.timelineController();
    const auto video = importOne(s, "video_ntsc.mp4"); // 2 s, has audio
    const auto image = importOne(s, "image.png");

    REQUIRE(tc.placeAssets({video, image}, track(s, 0), 10));
    const auto& tl = s.timeline();
    REQUIRE(tl.tracks[0].clips.size() == 2);
    const model::Clip& v = tl.tracks[0].clips[0];
    CHECK(v.kind == model::ClipKind::Video);
    CHECK(v.start == 10);
    CHECK(v.duration == 60); // 2 s at the 30 fps project rate
    const model::Clip& img = tl.tracks[0].clips[1];
    CHECK(img.kind == model::ClipKind::Image);
    CHECK(img.start == 70); // placed right after the video
    CHECK(img.duration == 150);
    REQUIRE(tl.tracks[2].clips.size() == 1); // audio of the video on "音声 1"
    CHECK(tl.tracks[2].clips[0].link == v.link);
    CHECK(tc.selection().size() == 3);

    // Dropping an audio file on a video track goes to an audio track instead.
    const auto audio = importOne(s, "audio.flac");
    REQUIRE(tc.placeAssets({audio}, track(s, 1), 200));
    CHECK(s.timeline().tracks[2].clips.size() + s.timeline().tracks[3].clips.size() == 2);

    // One undo step per placement.
    s.undo();
    CHECK(s.timeline().clipCount() == 3);
    s.undo();
    CHECK(s.timeline().clipCount() == 0);
    s.redo();
    CHECK(s.timeline().clipCount() == 3);

    // An asset in use cannot be removed from the library.
    s.removeAssets({video});
    CHECK(s.library().find(video));
}

TEST_CASE("controller: split, copy/paste, delete, tracks", "[timeline-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession s;
    auto& tc = s.timelineController();
    const auto video = importOne(s, "video_ntsc.mp4");
    REQUIRE(tc.placeAssets({video}, track(s, 0), 0));

    // Split without selection splits everything under the playhead.
    tc.clearSelection();
    tc.setPlayhead(20);
    REQUIRE(tc.splitAtPlayhead());
    CHECK(s.timeline().clipCount() == 4);
    CHECK(s.timeline().tracks[0].clips[1].start == 20);

    // Copy the right halves (video selects its audio) and paste at 100.
    tc.select({s.timeline().tracks[0].clips[1].id});
    CHECK(tc.selection().size() == 2);
    tc.copySelection();
    tc.setPlayhead(100);
    REQUIRE(tc.paste());
    CHECK(s.timeline().clipCount() == 6);
    CHECK(s.timeline().tracks[0].clips.back().start == 100);
    CHECK(tc.selection().size() == 2); // pasted clips are selected

    REQUIRE(tc.deleteSelection());
    CHECK(s.timeline().clipCount() == 4);
    CHECK(tc.selection().empty());

    // Tracks.
    REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    CHECK(s.timeline().tracks.size() == 5);
    CHECK(s.timeline().tracks[0].name == "映像 3");
    REQUIRE(tc.renameTrack(track(s, 0), QStringLiteral("テロップ")));
    REQUIRE(tc.addTextClip(track(s, 0), 30));
    CHECK(s.timeline().tracks[0].clips.front().kind == model::ClipKind::Text);
    REQUIRE(tc.setTrackLocked(track(s, 0), true));
    tc.select({s.timeline().tracks[0].clips.front().id});
    CHECK_FALSE(tc.deleteSelection()); // locked
    REQUIRE(tc.removeTrack(track(s, 0)) == false); // locked tracks cannot be removed either
    REQUIRE(tc.setTrackLocked(track(s, 0), false));
    REQUIRE(tc.removeTrack(track(s, 0)));
    CHECK(s.timeline().tracks.size() == 4);

    // History has one step per command; undo all the way back.
    while (s.history().canUndo()) {
        s.undo();
    }
    CHECK(s.timeline().clipCount() == 0);
    CHECK_FALSE(s.isModified());
}

TEST_CASE("canvas: drag to move, trim by edge, click to set playhead, wheel zoom", "[timeline-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    ActionManager actions;
    registerAppActions(actions);
    bindEditActions(actions, s);
    TimelinePanel panel(actions, s);
    panel.resize(1000, 400);
    panel.show();
    QApplication::processEvents();
    TimelineCanvas& canvas = *panel.canvas();
    auto& tc = s.timelineController();
    tc.setSnapEnabled(false);

    const auto image = importOne(s, "image.png");
    REQUIRE(tc.placeAssets({image}, track(s, 0), 0)); // 150 frames
    const model::ClipId id = s.timeline().tracks[0].clips[0].id;
    canvas.geometry().pixelsPerFrame = 2.0;
    canvas.geometry().scrollX = 0;
    canvas.update();

    // Drag the clip body 40 px right and one video track down -> +20 frames, track 1.
    QRect r = canvas.clipRect(0, s.timeline().tracks[0].clips[0]);
    const QPoint start(r.left() + 60, r.center().y());
    const int trackStep = TimelineGeometry::kVideoTrackHeight;
    drag(canvas, start, start + QPoint(40, trackStep));
    REQUIRE(s.timeline().tracks[1].clips.size() == 1);
    CHECK(s.timeline().tracks[1].clips[0].id == id);
    CHECK(s.timeline().tracks[1].clips[0].start == 20);

    // Trim the end edge 20 px left -> 10 frames shorter.
    r = canvas.clipRect(1, s.timeline().tracks[1].clips[0]);
    drag(canvas, QPoint(r.right() - 1, r.center().y()), QPoint(r.right() - 21, r.center().y()));
    CHECK(s.timeline().tracks[1].clips[0].duration == 140);

    // Trim the start edge 10 px right -> starts 5 frames later.
    r = canvas.clipRect(1, s.timeline().tracks[1].clips[0]);
    drag(canvas, QPoint(r.left() + 1, r.center().y()), QPoint(r.left() + 11, r.center().y()));
    CHECK(s.timeline().tracks[1].clips[0].start == 25);
    CHECK(s.timeline().tracks[1].clips[0].end() == 160);

    // Three gestures -> three undo steps (plus the placement).
    CHECK(s.history().size() == 4);

    // Click in an empty lane sets the playhead and clears the selection.
    const int emptyY = canvas.geometry().trackTop(s.timeline(), 0) + 10;
    const int x = static_cast<int>(canvas.geometry().frameToX(300));
    mouse(canvas, QEvent::MouseButtonPress, QPoint(x, emptyY));
    mouse(canvas, QEvent::MouseButtonRelease, QPoint(x, emptyY));
    CHECK(tc.playhead() == 300);
    CHECK(tc.selection().empty());

    // Moving onto an occupied spot is refused (no change, no undo step).
    REQUIRE(tc.placeAssets({}, track(s, 0), 0)); // no-op placement creates no step
    const auto steps = s.history().size();
    REQUIRE(tc.addTextClip(track(s, 0), 25));
    r = canvas.clipRect(0, s.timeline().tracks[0].clips[0]);
    drag(canvas, QPoint(r.left() + 20, r.center().y()), QPoint(r.left() + 20, r.center().y() + trackStep));
    CHECK(s.timeline().tracks[0].clips.size() == 1); // still on its own track
    CHECK(s.history().size() == steps + 1);

    // Wheel zooms around the cursor.
    const double before = canvas.geometry().pixelsPerFrame;
    QWheelEvent wheel(QPointF(500, 100), canvas.mapToGlobal(QPointF(500, 100)), QPoint(), QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&canvas, &wheel);
    CHECK(canvas.geometry().pixelsPerFrame > before);
}

TEST_CASE("canvas: dropping assets from the media panel", "[timeline-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("audio.flac"));
    AppSession s;
    ActionManager actions;
    registerAppActions(actions);
    TimelinePanel panel(actions, s);
    panel.resize(1000, 400);
    panel.show();
    QApplication::processEvents();
    TimelineCanvas& canvas = *panel.canvas();
    s.timelineController().setSnapEnabled(false);
    canvas.geometry().pixelsPerFrame = 2.0;

    const auto audio = importOne(s, "audio.flac");
    std::unique_ptr<QMimeData> mime(s.libraryModel().mimeData({s.libraryModel().indexOf(audio)}));
    REQUIRE(mime);
    const int y = canvas.geometry().trackTop(s.timeline(), 2) + 10; // "音声 1"
    const QPoint pos(static_cast<int>(canvas.geometry().frameToX(60)) + 1, y);

    QDragEnterEvent enter(pos, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &enter);
    CHECK(enter.isAccepted());
    QDragMoveEvent move(pos, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &move);
    CHECK(canvas.isDropPreviewValid());
    QDropEvent drop(QPointF(pos), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &drop);

    REQUIRE(s.timeline().tracks[2].clips.size() == 1);
    CHECK(s.timeline().tracks[2].clips[0].start == 60);
    CHECK(s.timeline().tracks[2].clips[0].asset == audio);
}

TEST_CASE("edit actions follow history and selection state", "[timeline-ui]")
{
    AppSession s;
    ActionManager actions;
    registerAppActions(actions);
    bindEditActions(actions, s);
    using namespace action_ids;
    CHECK_FALSE(actions.get(EditUndo)->isEnabled());
    CHECK_FALSE(actions.get(EditDelete)->isEnabled());
    CHECK_FALSE(actions.get(EditPaste)->isEnabled());

    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(track(s, 0), 0));
    CHECK(actions.get(EditUndo)->isEnabled());
    CHECK(actions.get(EditUndo)->text().contains(QStringLiteral("テキストの追加")));
    CHECK(actions.get(EditDelete)->isEnabled()); // new clip is selected
    actions.get(EditCopy)->trigger();
    CHECK(actions.get(EditPaste)->isEnabled());
    actions.get(PlaybackNextFrame)->trigger();
    CHECK(tc.playhead() == 1);
    actions.get(EditUndo)->trigger();
    CHECK(s.timeline().clipCount() == 0);
    CHECK(actions.get(EditRedo)->isEnabled());
    actions.get(TimelineSnap)->trigger();
    CHECK_FALSE(tc.snapEnabled());
}

TEST_CASE("project save / open / new through the session", "[timeline-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("作品.destiny"));
    model::Timeline saved;
    {
        AppSession s;
        const auto video = importOne(s, "video_ntsc.mp4");
        REQUIRE(s.timelineController().placeAssets({video}, track(s, 0), 15));
        REQUIRE(s.timelineController().addTextClip(track(s, 1), 0));
        CHECK(s.isModified());
        REQUIRE(s.saveProject(file).isEmpty());
        CHECK_FALSE(s.isModified());
        CHECK(s.projectName() == QStringLiteral("作品"));
        saved = s.timeline();
    }
    AppSession s;
    REQUIRE(s.openProject(file).isEmpty());
    CHECK(s.timeline() == saved);
    CHECK_FALSE(s.isModified());
    CHECK_FALSE(s.history().canUndo());
    REQUIRE(s.library().size() == 1);
    REQUIRE(waitForImports(s.importer())); // re-analysed after opening
    CHECK(s.library().assets()[0].status == model::AssetStatus::Ready);

    CHECK_FALSE(s.openProject(dir.filePath(QStringLiteral("missing.destiny"))).isEmpty());
    CHECK(s.timeline() == saved); // a failed open keeps the current project

    s.newProject();
    CHECK(s.timeline().clipCount() == 0);
    CHECK(s.library().size() == 0);
    CHECK(s.projectPath().isEmpty());
}

TEST_CASE("main window title shows the project name and modified state", "[timeline-ui]")
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    PanelRegistry panels;
    registerBuiltinPanels(panels);
    AppSession s;
    MainWindow w(panels, settings, s);
    w.show();
    CHECK(w.windowTitle().startsWith(QStringLiteral("無題")));
    CHECK_FALSE(w.isWindowModified());
    REQUIRE(s.timelineController().addTextClip(track(s, 0), 0));
    CHECK(w.isWindowModified());
    REQUIRE(s.saveProject(dir.filePath(QStringLiteral("p.destiny"))).isEmpty());
    CHECK_FALSE(w.isWindowModified());
    CHECK(w.windowTitle().startsWith(QStringLiteral("p")));
}

TEST_CASE("project settings change is undoable and guarded", "[timeline-ui]")
{
    AppSession s;
    model::RenderSettings st = s.project().settings;
    st.frameRate = FrameRate::fps60();
    st.width = 1280;
    st.height = 720;
    REQUIRE(s.changeSettings(st).isEmpty());
    CHECK(s.frameRate() == FrameRate::fps60());
    CHECK(s.isModified());
    s.undo();
    CHECK(s.frameRate() == FrameRate::fps30());
    CHECK(s.project().settings.width == 1920);
    s.redo();
    CHECK(s.project().settings.width == 1280);

    st.width = 1279; // odd
    CHECK_FALSE(s.changeSettings(st).isEmpty());

    // Once clips exist the frame rate is locked, other settings still change.
    REQUIRE(s.timelineController().addTextClip(track(s, 0), 0));
    st = s.project().settings;
    st.frameRate = FrameRate::fps24();
    CHECK_FALSE(s.changeSettings(st).isEmpty());
    st.frameRate = FrameRate::fps60();
    st.width = 3840;
    st.height = 2160;
    CHECK(s.changeSettings(st).isEmpty());
}
