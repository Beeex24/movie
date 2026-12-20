// モーショントラッキング in the application: tracking a real video on its
// own thread from the tracking window, saving the result, applying it.

#include "../media/TestMedia.h"

#include "AppSession.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "timeline/TimelineController.h"
#include "tracking/MotionTrackingDialog.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QSpinBox>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <functional>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;
using Catch::Approx;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 30000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

/// The test video: a checkered 40 px square, top-left at (60 + 2N, 50 + N).
model::ClipId placeTrackingVideo(AppSession& s)
{
    s.importer().importPaths({toQString(mediaPath("tracking.mp4"))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }));
    REQUIRE(s.timelineController().placeAssets({s.library().assets().back().id}, s.timeline().tracks[0].id, 0));
    return s.timeline().tracks[0].clips.front().id;
}

} // namespace

TEST_CASE("tracking a video in the tracking window and applying it", "[tracking-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("tracking.mp4"));
    AppSession s;
    const auto video = placeTrackingVideo(s);
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[1].id, 0));
    const auto text = s.timeline().tracks[1].clips.front().id;

    MotionTrackingDialog dialog(s, video);
    dialog.findChild<QSpinBox*>(QStringLiteral("tracking.pattern"))->setValue(48);
    dialog.findChild<QSpinBox*>(QStringLiteral("tracking.search"))->setValue(80);
    CHECK_FALSE(dialog.startTracking(true)); // no point yet
    dialog.showFrame(0);
    dialog.placePoint(80, 70); // the square's centre at frame 0
    REQUIRE(dialog.startTracking(true));
    CHECK(dialog.tracking());
    // The window stays responsive while it runs (events are processed).
    QApplication::processEvents();
    dialog.waitForTracking();
    INFO(dialog.status().toStdString());
    CHECK_FALSE(dialog.tracking());
    const model::Clip* c = s.timeline().findClip(video);
    REQUIRE(c->motionTracks.size() == 1);
    const auto& points = c->motionTracks[0].points;
    CHECK(points.size() == static_cast<std::size_t>(c->duration));
    for (const std::int64_t f : std::vector<std::int64_t>{10, 30, c->duration - 1}) {
        INFO(f);
        REQUIRE(points.count(f) == 1);
        const auto ff = static_cast<double>(f);
        CHECK(points.at(f).x == Approx(80.0 + 2.0 * ff).margin(1.0));
        CHECK(points.at(f).y == Approx(70.0 + 1.0 * ff).margin(1.0));
    }
    // One undo step for the whole run.
    s.undo();
    CHECK(s.timeline().findClip(video)->motionTracks.empty());
    s.redo();
    REQUIRE(s.timeline().findClip(video)->motionTracks.size() == 1);

    // Apply to the text: it moves like the square (the video is fitted 4.5x: 2 px -> 9 project px).
    const model::Transform before = s.timeline().findClip(text)->transform;
    REQUIRE(dialog.applyTo(text, true));
    const model::Clip* t = s.timeline().findClip(text);
    CHECK(model::valueAt(*t, model::param::kX, 0) == Approx(before.x).margin(0.01));
    CHECK(model::valueAt(*t, model::param::kX, 20) == Approx(before.x + 20 * 2 * 4.5).margin(4.5));
    CHECK(model::valueAt(*t, model::param::kY, 20) == Approx(before.y + 20 * 1 * 4.5).margin(4.5));
    s.undo();
    CHECK_FALSE(model::animationOf(*s.timeline().findClip(text), model::param::kX));

    // Backward from the middle, after placing a new point there.
    dialog.showFrame(40);
    dialog.placePoint(160, 110);
    REQUIRE(dialog.startTracking(false));
    dialog.waitForTracking();
    const auto& again = s.timeline().findClip(video)->motionTracks[0].points;
    CHECK(again.at(5).x == Approx(90.0).margin(1.0));
}

TEST_CASE("visual check of motion tracking", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    DESTINY_REQUIRE_MEDIA(mediaPath("tracking.mp4"));
    AppSession s;
    const auto video = placeTrackingVideo(s);
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[1].id, 0));
    MotionTrackingDialog dialog(s, video);
    dialog.resize(820, 640);
    dialog.findChild<QSpinBox*>(QStringLiteral("tracking.pattern"))->setValue(48);
    dialog.findChild<QSpinBox*>(QStringLiteral("tracking.search"))->setValue(80);
    dialog.show();
    dialog.showFrame(0);
    dialog.placePoint(80, 70);
    REQUIRE(dialog.startTracking(true));
    dialog.waitForTracking();
    dialog.showFrame(35);
    QApplication::processEvents();
    REQUIRE(dialog.grab().save(out + QStringLiteral("/tracking_dialog.png")));
}
