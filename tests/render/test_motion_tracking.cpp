// 追加開発 Phase 4: モーショントラッキング in the engine (the tracker on
// synthetic frames, mapping to the screen, applying to another object).

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Effects.h"
#include "destiny/render/MotionTracker.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;
using Catch::Approx;

namespace {

/// A detailed picture (smooth noise + a few shapes) moved by (dx, dy).
RgbaImage scene(int w, int h, double dx, double dy, bool withFeature = true)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const double u = x - dx, v = y - dy;
            double l = 0.45 + 0.08 * std::sin(u / 6.0) * std::cos(v / 8.0);
            if (withFeature) {
                // A bright cross-shaped feature with a dark ring, centred at (80, 60).
                const double r = std::hypot(u - 80, v - 60);
                l += 0.35 * std::exp(-r * r / 60.0) - 0.25 * std::exp(-(r - 9) * (r - 9) / 6.0);
                l += (std::abs(u - 80) < 2.0 && std::abs(v - 60) < 14.0) ? 0.2 : 0.0;
            }
            const auto c = static_cast<std::uint8_t>(std::clamp(l, 0.0, 1.0) * 255.0 + 0.5);
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = c;
            p[3] = 255;
        }
    }
    return img;
}

} // namespace

TEST_CASE("point tracker follows a moving feature with sub-pixel accuracy", "[tracking]")
{
    TrackerSettings s;
    s.patternSize = 32;
    s.searchSize = 80;
    PointTracker t(scene(200, 140, 0, 0), 80, 60, s);
    CHECK_FALSE(t.featureless());
    double maxErr = 0;
    for (int f = 1; f <= 20; ++f) {
        const double dx = 1.7 * f, dy = -0.6 * f; // not whole pixels
        const auto step = t.next(scene(200, 140, dx, dy));
        INFO(f);
        REQUIRE_FALSE(step.lost);
        CHECK(step.point.confidence > 0.9);
        maxErr = std::max({maxErr, std::abs(step.point.x - (80 + dx)), std::abs(step.point.y - (60 + dy))});
    }
    CHECK(maxErr < 0.35);
}

TEST_CASE("point tracker: fast motion, loss, featureless patterns", "[tracking]")
{
    TrackerSettings s;
    s.patternSize = 32;
    s.searchSize = 100;
    // Steady fast motion: the prediction keeps it inside the search square.
    PointTracker fast(scene(400, 140, 0, 0), 80, 60, s);
    for (int f = 1; f <= 8; ++f) {
        const auto step = fast.next(scene(400, 140, 22.0 * f, 0));
        REQUIRE_FALSE(step.lost);
        CHECK(step.point.x == Approx(80 + 22.0 * f).margin(0.5));
    }
    // The feature disappears: lost, with a low confidence.
    PointTracker gone(scene(200, 140, 0, 0), 80, 60, s);
    const auto lost = gone.next(scene(200, 140, 0, 0, false));
    CHECK(lost.lost);
    CHECK(lost.point.confidence < s.minConfidence);
    // A flat area: nothing to follow.
    PointTracker flat(RgbaImage(100, 100, 90, 90, 90, 255), 50, 50, s);
    CHECK(flat.featureless());
    CHECK(flat.next(RgbaImage(100, 100, 90, 90, 90, 255)).lost);
}

TEST_CASE("tracked points on screen and applied to another object", "[tracking]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    for (int i = 0; i < 3; ++i) {
        REQUIRE(edit::addTrack(tl, TrackKind::Video, 0, "v"));
    }
    // A 320x240 video fitted into 1920x1080: 1440x1080, so 1 video px = 4.5 project px.
    const auto added = p.assets().add("video.mp4");
    MediaInfo info;
    info.kind = MediaKind::Video;
    info.duration = *Time::fromSeconds(4);
    info.video = VideoStreamInfo{};
    info.video->width = 320;
    info.video->height = 240;
    p.assets().setProbeSucceeded(added.id, p.assets().find(added.id)->revision, info);
    Clip video;
    video.id = Uuid::generate();
    video.kind = ClipKind::Video;
    video.asset = added.id;
    video.start = 10;
    video.duration = 60;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, video, {}));
    MotionTrack track;
    track.id = Uuid::generate();
    track.name = "トラック 1";
    track.points[0] = {160, 120, 1.0}; // the centre
    track.points[1] = {170, 120, 0.95};
    track.points[2] = {170, 130, 0.9};
    REQUIRE(edit::setMotionTrack(tl, video.id, track));

    // On screen: through the picture's fitting, and the object's own placement.
    auto pos = trackedPosition(p, *tl.findClip(video.id), 1, track.points[1]);
    REQUIRE(pos);
    CHECK((*pos)[0] == Approx(45.0));
    CHECK((*pos)[1] == Approx(0.0).margin(1e-9));
    Transform vt;
    vt.x = 100;
    vt.scaleX = vt.scaleY = 0.5;
    vt.rotation = 90;
    REQUIRE(edit::setTransform(tl, video.id, vt));
    pos = trackedPosition(p, *tl.findClip(video.id), 1, track.points[1]);
    CHECK((*pos)[0] == Approx(100.0).margin(1e-9)); // 45 x 0.5 turned 90° = (0, 22.5)
    CHECK((*pos)[1] == Approx(22.5));
    REQUIRE(edit::setTransform(tl, video.id, Transform{}));

    // Applying: a text from frame 11 on, keeping where it is.
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.text = "t";
    text.start = 11;
    text.duration = 30;
    text.transform.x = -300;
    text.transform.y = 50;
    REQUIRE(edit::insertClip(tl, tl.tracks[1].id, text, {}));
    std::string error;
    auto keys = trackToTarget(p, *tl.findClip(video.id), track, *tl.findClip(text.id), true, &error);
    INFO(error);
    REQUIRE(keys.size() == 2); // video frames 1 and 2 are the text's frames 0 and 1
    CHECK(keys[0].frame == 0);
    CHECK(keys[0].x == Approx(-300.0));
    CHECK(keys[0].y == Approx(50.0));
    CHECK(keys[1].x == Approx(-300.0).margin(1e-9));
    CHECK(keys[1].y == Approx(50.0 + 45.0)); // 10 video px down
    // Onto the feature itself.
    keys = trackToTarget(p, *tl.findClip(video.id), track, *tl.findClip(text.id), false);
    CHECK(keys[0].x == Approx(45.0));
    // A target with a turned parent gets values in its parent's axes.
    Clip null = edit::makeNullClip(60);
    null.start = 0;
    null.transform.rotation = 90;
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, null, {}));
    REQUIRE(edit::setParent(tl, text.id, null.id));
    keys = trackToTarget(p, *tl.findClip(video.id), track, *tl.findClip(text.id), false);
    CHECK(keys[0].x == Approx(0.0).margin(1e-9)); // screen (45, 0) is (0, -45) in a parent turned 90°
    CHECK(keys[0].y == Approx(-45.0));
    // A point of an effect on the video itself (部分ぼかし's centre): object pixels from the
    // picture's centre, wherever the video is placed.
    REQUIRE(edit::setTransform(tl, video.id, vt)); // moved, scaled, turned: no difference
    registerBuiltinEffects();
    const Effect blur = makeEffect(*findEffectInfo(effect_type::kPartialBlur));
    REQUIRE(edit::addEffect(tl, video.id, blur, 0));
    const Uuid blurId = tl.findClip(video.id)->effects[0].id;
    auto pkeys = trackToEffectPoint(p, *tl.findClip(video.id), track, blurId, "center", false, &error);
    REQUIRE(pkeys.size() == 3);
    CHECK(pkeys[0].frame == 0);
    CHECK(pkeys[0].x == Approx(0.0).margin(1e-9));
    CHECK(pkeys[1].x == Approx(45.0)); // 10 video px x 4.5
    CHECK(pkeys[2].y == Approx(45.0));
    pkeys = trackToEffectPoint(p, *tl.findClip(video.id), track, blurId, "center", true);
    CHECK(pkeys[0].x == Approx(0.0).margin(1e-9)); // its current centre (0, 0) is on the feature
    CHECK(trackToEffectPoint(p, *tl.findClip(video.id), track, Uuid::generate(), "center", false).empty());
    // Not to itself; nothing in common in time.
    CHECK(trackToTarget(p, *tl.findClip(video.id), track, *tl.findClip(video.id), true, &error).empty());
    CHECK_FALSE(error.empty());
}
