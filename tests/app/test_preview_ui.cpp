#include "../media/TestMedia.h"

#include "AppSession.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "playback/PlaybackController.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewRenderer.h"
#include "preview/PreviewView.h"
#include "timeline/TimelineController.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

int level(const QImage& img, int x, int y)
{
    const double rgb = qRed(img.pixel(x, y));
    return static_cast<int>(std::lround((rgb * 219.0 / 255.0 + 16.0 - 24.0) / 13.0));
}

/// Frame index of the generated test video drawn into `area` of the image.
int frameIndexIn(const QImage& img, const QRect& area)
{
    const int y = area.center().y();
    return level(img, area.left() + area.width() / 4, y) + 16 * level(img, area.left() + area.width() * 3 / 4, y);
}

model::AssetId importReady(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    REQUIRE(s.library().size() >= 1);
    return s.library().assets().back().id;
}

} // namespace

TEST_CASE("renderer decodes the exact frame and keeps only the newest request", "[preview]")
{
    const auto file = mediaPath("frames_30.mp4");
    DESTINY_REQUIRE_MEDIA(file);
    PreviewRenderer renderer;
    QImage last;
    qint64 lastFrame = -1;
    int results = 0;
    QObject::connect(&renderer, &PreviewRenderer::frameRendered, [&](const QImage& img, qint64 frame, quint64, double, const LayerBoxes&) {
        last = img;
        lastFrame = frame;
        ++results;
    });

    const Uuid asset = Uuid::generate();
    auto makeRequest = [&](int sourceFrame, quint64 serial) {
        RenderRequest r;
        r.plan.frame = sourceFrame;
        r.plan.width = 128;
        r.plan.height = 64;
        render::Layer layer;
        layer.kind = render::LayerKind::Picture;
        layer.asset = asset;
        layer.sourceTime = *frameToTime(sourceFrame, FrameRate::fps30());
        layer.rect = {0, 0, 128, 64};
        layer.centerX = 64;
        layer.centerY = 32;
        r.plan.layers.push_back(layer);
        r.assetPaths[asset] = file;
        r.serial = serial;
        return r;
    };

    renderer.request(makeRequest(37, 1));
    REQUIRE(waitUntil([&] { return results == 1; }));
    CHECK(lastFrame == 37);
    CHECK(frameIndexIn(last, last.rect()) == 37);

    // A burst of requests (scrubbing): the final result is the last request.
    results = 0;
    for (int f = 0; f < 40; ++f) {
        renderer.request(makeRequest(f * 3 % 120, static_cast<quint64>(f + 2)));
    }
    REQUIRE(waitUntil([&] { return lastFrame == 39 * 3 % 120; }));
    QApplication::processEvents();
    CHECK(results < 40); // older requests were dropped
    CHECK(frameIndexIn(last, last.rect()) == 117);
}

TEST_CASE("presenter shows the timeline frame under the playhead", "[preview]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("frames_30.mp4"));
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // 480x270 canvas
    const auto asset = importReady(s, "frames_30.mp4");
    auto& tc = s.timelineController();
    REQUIRE(tc.placeAssets({asset}, s.timeline().tracks[0].id, 10));

    // 128x64 video fitted into 480x270 -> 480x240 at y=15.
    const QRect area(0, 15, 480, 240);
    for (int playhead : {47, 10, 129, 75}) {
        INFO("playhead " << playhead);
        tc.setPlayhead(playhead);
        REQUIRE(waitUntil([&] { return presenter.currentFrame() == playhead; }));
        CHECK(presenter.currentImage().size() == QSize(480, 270));
        CHECK(frameIndexIn(presenter.currentImage(), area) == playhead - 10);
    }

    // Before the clip: black frame.
    tc.setPlayhead(0);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 0; }));
    CHECK(qRed(presenter.currentImage().pixel(240, 135)) == 0);

    // A text clip on the track below is drawn on top of the video.
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 40));
    tc.setPlayhead(50);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 50; }));
    const QImage withText = presenter.currentImage();
    REQUIRE(s.timelineController().setTrackVisible(s.timeline().tracks[1].id, false));
    REQUIRE(waitUntil([&] { return presenter.currentImage() != withText; }));
    CHECK(frameIndexIn(presenter.currentImage(), area) == 40);

    // Undo restores the text layer.
    s.undo();
    REQUIRE(waitUntil([&] { return presenter.currentImage() == withText; }));
}

TEST_CASE("playback runs in real time, pauses, stops and ends", "[preview]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("frames_30.mp4"));
    AppSession s;
    const auto asset = importReady(s, "frames_30.mp4"); // 4 s = 120 frames
    auto& tc = s.timelineController();
    auto& pb = s.playback();
    REQUIRE(tc.placeAssets({asset}, s.timeline().tracks[0].id, 0));

    tc.setPlayhead(20);
    pb.play();
    CHECK(pb.isPlaying());
    QElapsedTimer t;
    t.start();
    waitUntil([] { return false; }, 400);
    const double expected = 20 + static_cast<double>(t.elapsed()) * 30.0 / 1000.0;
    const auto reached = tc.playhead();
    CHECK(reached > 20);
    CHECK(std::abs(static_cast<double>(reached) - expected) <= 4.0); // clock-driven, no drift

    pb.pause();
    const auto paused = tc.playhead();
    waitUntil([] { return false; }, 150);
    CHECK(tc.playhead() == paused);
    CHECK_FALSE(pb.isPlaying());

    pb.play();
    waitUntil([] { return false; }, 100);
    pb.stop(); // back to where this playback started
    CHECK(tc.playhead() == paused);

    // Playback stops on the last frame.
    tc.setPlayhead(110);
    pb.play();
    REQUIRE(waitUntil([&] { return !pb.isPlaying(); }, 3000));
    CHECK(tc.playhead() == 119);
    // Playing again from the end starts at 0.
    pb.play();
    CHECK(tc.playhead() < 5);
    pb.pause();

    // Scrubbing while playing continues from the new position.
    tc.setPlayhead(60);
    pb.play();
    waitUntil([] { return false; }, 100);
    tc.setPlayhead(10);
    waitUntil([] { return false; }, 50);
    CHECK(tc.playhead() < 20);
    pb.pause();

    // An empty timeline does not start playing.
    AppSession empty;
    empty.playback().play();
    CHECK_FALSE(empty.playback().isPlaying());
}

TEST_CASE("preview view falls back gracefully", "[preview]")
{
    QWidget parent;
    PreviewView* view = createPreviewView(&parent);
    REQUIRE(view);
    REQUIRE(view->widget());
    CHECK(view->isHardwareAccelerated() == openGLAvailable());
    view->setCanvasSize(QSize(1920, 1080));
    QImage img(64, 36, QImage::Format_RGBA8888);
    img.fill(Qt::red);
    view->setFrame(img);
    parent.resize(320, 200);
    parent.show();
    QApplication::processEvents();
    SUCCEED();
}
