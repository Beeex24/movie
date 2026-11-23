#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;

namespace {

AssetId addReadyAsset(Project& p, const char* name, int w, int h, int seconds, int rotation = 0)
{
    const auto r = p.assets().add(name);
    MediaInfo info;
    info.kind = MediaKind::Video;
    info.duration = *Time::fromSeconds(seconds);
    info.video = VideoStreamInfo{};
    info.video->width = w;
    info.video->height = h;
    info.video->rotationDegrees = rotation;
    p.assets().setProbeSucceeded(r.id, p.assets().find(r.id)->revision, info);
    return r.id;
}

Clip clipOf(const MediaAsset& a, ClipKind kind, std::int64_t start, std::int64_t dur, std::int64_t inFrames = 0)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.asset = a.id;
    c.start = start;
    c.duration = dur;
    c.sourceIn = *frameToTime(inFrames, FrameRate::fps30());
    return c;
}

} // namespace

TEST_CASE("fitRect letterboxes and pillarboxes with integer math", "[plan]")
{
    CHECK(fitRect(1920, 1080, 1920, 1080) == Rect{0, 0, 1920, 1080});
    CHECK(fitRect(1280, 720, 1920, 1080) == Rect{0, 0, 1920, 1080});
    CHECK(fitRect(1080, 1920, 1920, 1080) == Rect{656, 0, 608, 1080}); // portrait: pillarbox
    CHECK(fitRect(4, 3, 1920, 1080) == Rect{240, 0, 1440, 1080});
    CHECK(fitRect(2560, 1080, 1920, 1080) == Rect{0, 135, 1920, 810}); // 21:9: letterbox
    CHECK(fitRect(0, 0, 100, 50) == Rect{0, 0, 100, 50});
}

TEST_CASE("frame plan: active clips, layer order, source time", "[plan]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline; // V1, V2, A1, A2
    const auto wide = addReadyAsset(p, "wide.mp4", 1920, 1080, 10);
    const auto phone = addReadyAsset(p, "phone.mp4", 1920, 1080, 10, 90);
    const auto& lib = p.assets();
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, clipOf(*lib.find(wide), ClipKind::Video, 0, 100, 15), {}));
    REQUIRE(edit::insertClip(tl, tl.tracks[1].id, clipOf(*lib.find(phone), ClipKind::Video, 50, 100), {}));
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.text = "字幕";
    text.start = 0;
    text.duration = 10;
    REQUIRE(edit::addTrack(tl, TrackKind::Video, 2, "テロップ"));
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, text, {}));
    // Audio clips never produce layers.
    REQUIRE(edit::insertClip(tl, tl.tracks[3].id, clipOf(*lib.find(wide), ClipKind::Audio, 0, 100), {}));

    FramePlan at5 = buildFramePlan(p, 5, 1920, 1080);
    REQUIRE(at5.layers.size() == 2);
    CHECK(at5.layers[0].kind == LayerKind::Picture);   // V1 at the back
    CHECK(at5.layers[1].kind == LayerKind::Text);      // lower track drawn on top
    CHECK(at5.layers[1].text == "字幕");
    CHECK(at5.layers[1].textStyle.fontSize == 72.0);
    CHECK(at5.layers[1].textScaleX == 1.0);
    CHECK(at5.layers[1].centerX == 960.0);
    CHECK(at5.layers[0].sourceTime == *frameToTime(20, FrameRate::fps30())); // in-point 15 + 5

    FramePlan at60 = buildFramePlan(p, 60, 1920, 1080);
    REQUIRE(at60.layers.size() == 2);
    CHECK(at60.layers[1].asset == phone);
    CHECK(at60.layers[1].rect == Rect{656, 0, 608, 1080}); // rotated portrait fitted
    CHECK(at60.layers[1].sourceTime == *frameToTime(10, FrameRate::fps30()));

    // Half-resolution preview scales the geometry.
    CHECK(buildFramePlan(p, 60, 960, 540).layers[1].rect == Rect{328, 0, 304, 540});

    // Exclusive clip end; empty frame.
    CHECK(buildFramePlan(p, 149, 1920, 1080).layers.size() == 1);
    CHECK(buildFramePlan(p, 150, 1920, 1080).layers.empty());

    // Hidden track -> skipped.
    REQUIRE(edit::setTrackVisible(tl, tl.tracks[0].id, false));
    CHECK(buildFramePlan(p, 5, 1920, 1080).layers.size() == 1);
}

TEST_CASE("frame plan: missing or analysing media becomes a placeholder", "[plan]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const auto id = addReadyAsset(p, "gone.mp4", 1280, 720, 5);
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, clipOf(*p.assets().find(id), ClipKind::Video, 0, 30), {}));
    p.assets().refreshLinkStatus(); // file does not exist -> Missing
    const FramePlan plan = buildFramePlan(p, 0, 1920, 1080);
    REQUIRE(plan.layers.size() == 1);
    CHECK(plan.layers[0].kind == LayerKind::Placeholder);
    CHECK(plan.layers[0].text == "gone.mp4");
}

TEST_CASE("compositing blends straight alpha and clips to the canvas", "[plan]")
{
    RgbaImage canvas(4, 2, 0, 0, 0, 255);
    RgbaImage red(2, 2, 255, 0, 0, 255);
    compositeLayer(canvas, red, Rect{0, 0, 2, 2}, 1.0);
    CHECK(canvas.pixel(0, 0)[0] == 255);
    CHECK(canvas.pixel(2, 0)[0] == 0);

    // 50% opacity blue over red.
    RgbaImage blue(2, 2, 0, 0, 255, 255);
    compositeLayer(canvas, blue, Rect{1, 0, 2, 2}, 0.5);
    const auto* px = canvas.pixel(1, 0);
    CHECK(std::abs(px[0] - 128) <= 1);
    CHECK(std::abs(px[2] - 128) <= 1);
    CHECK(canvas.pixel(0, 0)[2] == 0);

    // Transparent pixels change nothing; partially outside is clipped, no crash.
    RgbaImage clear(2, 2, 255, 255, 255, 0);
    compositeLayer(canvas, clear, Rect{0, 0, 2, 2}, 1.0);
    CHECK(canvas.pixel(0, 0)[1] == 0);
    compositeLayer(canvas, red, Rect{3, 1, 2, 2}, 1.0);
    compositeLayer(canvas, red, Rect{-1, -1, 2, 2}, 1.0);
    CHECK(canvas.pixel(3, 1)[0] == 255);
    CHECK(canvas.pixel(0, 0)[0] == 255);
}

TEST_CASE("rotateImage", "[plan]")
{
    RgbaImage img(2, 1);
    img.pixel(0, 0)[0] = 10;
    img.pixel(1, 0)[0] = 20;
    const RgbaImage r90 = rotateImage(img, 90);
    CHECK(r90.width == 1);
    CHECK(r90.height == 2);
    CHECK(r90.pixel(0, 0)[0] == 10);
    CHECK(r90.pixel(0, 1)[0] == 20);
    const RgbaImage r270 = rotateImage(img, 270);
    CHECK(r270.pixel(0, 0)[0] == 20);
    CHECK(rotateImage(img, 180).pixel(0, 0)[0] == 20);
}

TEST_CASE("frame plan applies transform and fades", "[plan]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const auto id = addReadyAsset(p, "a.mp4", 1920, 1080, 10);
    Clip c = clipOf(*p.assets().find(id), ClipKind::Video, 0, 100);
    c.transform.x = 200;
    c.transform.y = -100;
    c.transform.scaleX = 0.5;
    c.transform.scaleY = 0.25;
    c.transform.rotation = 30;
    c.transform.opacity = 0.8;
    c.fade = Fade{10, 0};
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, c, {}));

    const FramePlan full = buildFramePlan(p, 5, 1920, 1080);
    REQUIRE(full.layers.size() == 1);
    const Layer& l = full.layers[0];
    CHECK(l.centerX == 1160.0);
    CHECK(l.centerY == 440.0);
    CHECK(l.rect == Rect{680, 305, 960, 270});
    CHECK(l.rotation == 30.0);
    CHECK(std::abs(l.opacity - 0.4) < 1e-9); // 0.8 x fade 5/10

    // Preview at 1/2: same picture, half the pixels.
    const Layer half = buildFramePlan(p, 50, 960, 540).layers[0];
    CHECK(half.centerX == 580.0);
    CHECK(half.rect.width == 480);
    CHECK(half.opacity == 0.8);

    // First frame of a fade-in is fully transparent: skipped entirely.
    CHECK(buildFramePlan(p, 0, 1920, 1080).layers.empty());
}

TEST_CASE("rotated compositing", "[plan]")
{
    // 90 degrees of an opaque image equals rotateImage, pixel for pixel.
    RgbaImage img(4, 2);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 4; ++x) {
            img.pixel(x, y)[0] = static_cast<std::uint8_t>(x * 60 + y * 10);
        }
    }
    RgbaImage canvas(10, 10, 0, 0, 0, 255);
    compositeTransformed(canvas, img, 5.0, 5.0, 90.0, 1.0);
    const RgbaImage expected = rotateImage(img, 90); // 2x4
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 2; ++x) {
            INFO(x << "," << y);
            CHECK(std::abs(canvas.pixel(4 + x, 3 + y)[0] - expected.pixel(x, y)[0]) <= 1);
        }
    }
    CHECK(canvas.pixel(0, 0)[0] == 0);

    // Interior of a rotated opaque square keeps its exact colour (no darkening).
    RgbaImage white(40, 40, 255, 255, 255, 255);
    RgbaImage c2(100, 100, 0, 0, 0, 255);
    compositeTransformed(c2, white, 50, 50, 45.0, 1.0);
    CHECK(c2.pixel(50, 50)[0] == 255);
    CHECK(c2.pixel(50, 25)[0] == 255);    // inside the diamond
    CHECK(c2.pixel(25, 25)[0] == 0);      // corner area stays black
    // Edge pixels are partially covered: between black and white.
    int partial = 0;
    for (int x = 0; x < 100; ++x) {
        const int v = c2.pixel(x, 50)[0];
        partial += (v > 10 && v < 245) ? 1 : 0;
    }
    CHECK(partial >= 2);
}
