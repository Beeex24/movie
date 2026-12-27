#include "destiny/model/Animate.h"
#include "destiny/model/ProjectSerializer.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>

using namespace destiny;
using namespace destiny::model;

namespace {

const FrameRate kRate = FrameRate::fps30();

EditContext ctx()
{
    EditContext c;
    c.frameRate = kRate;
    c.assetDuration = [](const AssetId&) { return std::optional<Time>(*Time::fromSeconds(100)); };
    return c;
}

bool near(double a, double b, double eps = 1e-9)
{
    return std::abs(a - b) <= eps;
}

struct Fixture {
    Timeline tl = defaultTimeline();
    ClipId video;
    ClipId audio;
    Fixture()
    {
        Clip v;
        v.id = Uuid::generate();
        v.kind = ClipKind::Video;
        v.asset = Uuid::generate();
        v.start = 100;
        v.duration = 100;
        Clip a = v;
        a.id = Uuid::generate();
        a.kind = ClipKind::Audio;
        video = v.id;
        audio = a.id;
        REQUIRE(edit::insertClip(tl, tl.tracks[0].id, v, ctx()));
        REQUIRE(edit::insertClip(tl, tl.tracks[2].id, a, ctx()));
    }
    const Clip& clip(const ClipId& id) const { return *tl.findClip(id); }
};

} // namespace

TEST_CASE("interpolation curves", "[keyframes]")
{
    for (Interpolation i : {Interpolation::Linear, Interpolation::EaseIn, Interpolation::EaseOut,
                            Interpolation::EaseInOut, Interpolation::Curve}) {
        INFO(toString(i));
        CHECK(ease(i, 0.0) == 0.0);
        CHECK(near(ease(i, 1.0), 1.0));
        double last = 0.0;
        for (int s = 1; s <= 100; ++s) { // monotonic
            const double v = ease(i, s / 100.0);
            CHECK(v >= last - 1e-12);
            last = v;
        }
        CHECK(interpolationFromString(toString(i)) == i);
    }
    CHECK(ease(Interpolation::Linear, 0.25) == 0.25);
    CHECK(ease(Interpolation::Hold, 0.99) == 0.0);
    CHECK(ease(Interpolation::EaseIn, 0.5) < 0.5);
    CHECK(ease(Interpolation::EaseOut, 0.5) > 0.5);
    CHECK(near(ease(Interpolation::EaseInOut, 0.5), 0.5));
    CHECK(ease(Interpolation::EaseInOut, 0.25) < 0.25);
    CHECK_FALSE(interpolationFromString("bezier"));
}

TEST_CASE("animation evaluation", "[keyframes]")
{
    Animation a;
    a.set({10, 100.0, Interpolation::Linear});
    a.set({0, 0.0, Interpolation::Linear});
    a.set({20, 50.0, Interpolation::Hold});
    a.set({30, 0.0, Interpolation::Linear});
    REQUIRE(a.keys.size() == 4);
    CHECK(a.keys[0].frame == 0); // kept sorted
    CHECK(a.valueAt(-5) == 0.0); // before the first: first value
    CHECK(a.valueAt(5) == 50.0);
    CHECK(a.valueAt(2.5) == 25.0); // fractional frames (audio)
    CHECK(a.valueAt(15) == 75.0);
    CHECK(a.valueAt(29) == 50.0); // hold until the next key
    CHECK(a.valueAt(30) == 0.0);
    CHECK(a.valueAt(1000) == 0.0);
    a.set({10, 7.0, Interpolation::EaseIn}); // replace
    CHECK(a.keys.size() == 4);
    CHECK(a.find(10)->value == 7.0);
    CHECK(a.previous(10) == 0);
    CHECK(a.next(10) == 20);
    CHECK_FALSE(a.next(30));
    CHECK(a.remove(20));
    CHECK_FALSE(a.remove(20));
    a.shift(5);
    CHECK(a.keys.front().frame == 5);
}

TEST_CASE("keyframe edits on placement, volume and effects", "[keyframes]")
{
    Fixture f;
    // Without keyframes setValueAt changes the plain value.
    REQUIRE(edit::setValueAt(f.tl, f.video, param::kX, 10, 50.0));
    CHECK(f.clip(f.video).transform.x == 50.0);

    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kX, {0, -100.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kX, {60, 200.0, Interpolation::Linear}));
    CHECK(transformAt(f.clip(f.video), 30).x == 50.0);
    CHECK(transformAt(f.clip(f.video), 0).x == -100.0);
    CHECK(valueAt(f.clip(f.video), param::kX, 60) == 200.0);

    // With keyframes setValueAt adds a key that keeps the segment's curve.
    REQUIRE(edit::setKeyframeInterpolation(f.tl, f.video, param::kX, 0, Interpolation::EaseOut));
    REQUIRE(edit::setValueAt(f.tl, f.video, param::kX, 30, 0.0));
    const Animation* x = animationOf(f.clip(f.video), param::kX);
    REQUIRE(x);
    REQUIRE(x->keys.size() == 3);
    CHECK(x->find(30)->interp == Interpolation::EaseOut);
    CHECK(f.clip(f.video).transform.x == 50.0); // plain value untouched while animated

    // applyTransformAt: only changed fields, animated ones get keys.
    Transform t = transformAt(f.clip(f.video), 45);
    t.x += 10;
    t.rotation = 30;
    REQUIRE(edit::applyTransformAt(f.tl, f.video, 45, t));
    CHECK(animationOf(f.clip(f.video), param::kX)->find(45));
    CHECK(f.clip(f.video).transform.rotation == 30.0);
    CHECK_FALSE(animationOf(f.clip(f.video), param::kRotation));

    // Ranges.
    const Timeline before = f.tl;
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::kOpacity, {0, 1.5, Interpolation::Linear}));
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::kScaleX, {0, 0.0, Interpolation::Linear}));
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::kX, {0, NAN, Interpolation::Linear}));
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::kVolume, {0, 1.0, Interpolation::Linear})); // video
    CHECK_FALSE(edit::setKeyframe(f.tl, f.audio, param::kX, {0, 1.0, Interpolation::Linear}));      // audio
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, "transform.nope", {0, 1.0, Interpolation::Linear}));
    CHECK_FALSE(edit::removeKeyframe(f.tl, f.video, param::kX, 999));
    CHECK(f.tl == before);

    // Volume on audio.
    REQUIRE(edit::setKeyframe(f.tl, f.audio, param::kVolume, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(f.tl, f.audio, param::kVolume, {10, 2.0, Interpolation::Linear}));
    CHECK(volumeAt(f.clip(f.audio), 5) == 1.0);
    CHECK(volumeAt(f.clip(f.audio), 2.5) == 0.5);

    // Effect parameter.
    const Effect blur = makeEffect(*findEffectInfo(effect_type::kBlur));
    REQUIRE(edit::addEffect(f.tl, f.video, blur, 0));
    const std::string radius = param::effect(blur.id, "radius");
    REQUIRE(edit::setKeyframe(f.tl, f.video, radius, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(f.tl, f.video, radius, {20, 40.0, Interpolation::Linear}));
    CHECK(effectAt(f.clip(f.video).effects[0], 10).value("radius") == 20.0);
    CHECK(valueAt(f.clip(f.video), radius, 10) == 20.0);
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, radius, {5, 600.0, Interpolation::Linear}));
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::effect(blur.id, "fixedSize"), {5, 1.0, Interpolation::Linear}));
    CHECK(keyframeFrames(f.clip(f.video)) == std::vector<std::int64_t>{0, 20, 30, 45, 60});

    // Every animatable value of the clip is listed.
    bool listed = false;
    for (const auto& info : animatableValues(f.clip(f.video))) {
        listed = listed || info.path == radius;
    }
    CHECK(listed);

    // Removing the last keyframe keeps its value; clearing keeps the value at a frame.
    REQUIRE(edit::removeKeyframe(f.tl, f.video, radius, 0));
    REQUIRE(edit::removeKeyframe(f.tl, f.video, radius, 20));
    CHECK_FALSE(animationOf(f.clip(f.video), radius));
    CHECK(f.clip(f.video).effects[0].value("radius") == 40.0);
    REQUIRE(edit::clearAnimation(f.tl, f.video, param::kX, 15));
    CHECK_FALSE(animationOf(f.clip(f.video), param::kX));
    CHECK(near(f.clip(f.video).transform.x, transformAt(before.findClip(f.video)[0], 15).x));

    // Locked tracks.
    REQUIRE(edit::setTrackLocked(f.tl, f.tl.tracks[0].id, true));
    CHECK_FALSE(edit::setKeyframe(f.tl, f.video, param::kY, {0, 1.0, Interpolation::Linear}));
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("keyframes stay with the content when trimming and splitting", "[keyframes]")
{
    Fixture f;
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kRotation, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kRotation, {90, 360.0, Interpolation::EaseInOut}));
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kOpacity, {99, 0.25, Interpolation::Linear}));
    auto rotationAtTimeline = [&](const ClipId& id, std::int64_t frame) {
        const Clip& c = f.clip(id);
        return transformAt(c, static_cast<double>(frame - c.start)).rotation;
    };
    const double at150 = rotationAtTimeline(f.video, 150);

    // Trim the start by 20 frames: the same timeline frame shows the same value.
    REQUIRE(edit::trimStart(f.tl, f.video, 120, ctx()));
    CHECK(near(rotationAtTimeline(f.video, 150), at150));
    CHECK(animationOf(f.clip(f.video), param::kRotation)->keys.front().frame == -20); // outside, still shaping
    REQUIRE(edit::trimStart(f.tl, f.video, 100, ctx()));                              // and back
    CHECK(animationOf(f.clip(f.video), param::kRotation)->keys.front().frame == 0);

    // Split: both parts continue the same motion.
    std::map<std::int64_t, double> beforeSplit;
    for (std::int64_t frame : {100, 120, 139, 140, 170, 199}) {
        beforeSplit[frame] = rotationAtTimeline(f.video, frame);
    }
    std::vector<ClipId> created;
    REQUIRE(edit::splitClips(f.tl, {f.video}, 140, ctx(), &created));
    REQUIRE(created.size() == 1);
    for (std::int64_t frame : {100, 120, 139}) {
        CHECK(near(rotationAtTimeline(f.video, frame), beforeSplit[frame]));
    }
    for (std::int64_t frame : {140, 170, 199}) {
        CHECK(near(rotationAtTimeline(created[0], frame), beforeSplit[frame]));
    }
    CHECK(near(rotationAtTimeline(created[0], 150), at150));
    CHECK(near(rotationAtTimeline(created[0], 140),
               animationOf(f.clip(f.video), param::kRotation)->valueAt(40))); // continuous across the cut

    // Moving a clip does not change its keyframes (they are clip-relative).
    const Animation before = *animationOf(f.clip(created[0]), param::kRotation);
    REQUIRE(edit::moveClips(f.tl, {created[0]}, 50, 0, TrackKind::Video));
    CHECK(*animationOf(f.clip(created[0]), param::kRotation) == before);
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("keyframes are saved and loaded", "[keyframes][serializer]")
{
    Project p;
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.text = "a";
    text.duration = 60;
    Effect blur = makeEffect(*findEffectInfo(effect_type::kBlur));
    text.effects = {blur};
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, text, ctx()));
    auto& tl = p.mainScene().timeline;
    REQUIRE(edit::setKeyframe(tl, text.id, param::kX, {0, -10.5, Interpolation::EaseIn}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kX, {30, 10.25, Interpolation::Hold}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::effect(blur.id, "radius"), {-5, 3.0, Interpolation::EaseInOut}));

    std::string json = serializeProject(p, {});
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.tracks[0].clips[0] == tl.tracks[0].clips[0]);

    // Duplicate frames and unknown curves are rejected.
    std::string dup = json;
    const auto pos = dup.find("\"frame\": 30");
    REQUIRE(pos != std::string::npos);
    dup.replace(pos, std::string("\"frame\": 30").size(), "\"frame\": 0");
    CHECK_FALSE(parseProject(dup, {}).data);
    std::string curve = json;
    const auto h = curve.find("\"hold\"");
    curve.replace(h, 6, "\"wobble\"");
    CHECK_FALSE(parseProject(curve, {}).data);
}

TEST_CASE("curve interpolation passes through every key smoothly", "[keyframes]")
{
    Animation a;
    a.set({0, 0.0, Interpolation::Curve});
    a.set({10, 100.0, Interpolation::Curve});
    a.set({20, 0.0, Interpolation::Curve});
    CHECK(a.valueAt(0) == 0.0);
    CHECK(near(a.valueAt(10), 100.0));
    CHECK(a.valueAt(20) == 0.0);
    // Rounded peak: before the middle key the curve is above the straight line.
    CHECK(a.valueAt(8) > 80.0);
    // Continuous slope at the middle key (no corner like Linear).
    const double left = a.valueAt(10) - a.valueAt(9.9);
    const double right = a.valueAt(10.1) - a.valueAt(10);
    CHECK(std::abs(left - right) < 0.5);
    // Two keys only: a straight line.
    Animation two;
    two.set({0, 0.0, Interpolation::Curve});
    two.set({10, 100.0, Interpolation::Curve});
    CHECK(near(two.valueAt(5), 50.0));
    CHECK(interpolationFromString("curve") == Interpolation::Curve);
}

TEST_CASE("X and Y are keyed together as the position", "[keyframes]")
{
    Fixture f;
    REQUIRE(edit::setValueAt(f.tl, f.video, param::kY, 0, 40.0)); // plain value, no keys yet
    // A key on X alone makes Y keyed too, holding its value: no jump.
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kX, {0, 0.0, Interpolation::EaseOut}));
    const Animation* y = animationOf(f.clip(f.video), param::kY);
    REQUIRE(y);
    REQUIRE(y->find(0));
    CHECK(y->find(0)->value == 40.0);
    CHECK(y->find(0)->interp == Interpolation::EaseOut);

    // Dragging the object at another frame (both values change) gives one point.
    Transform t = transformAt(f.clip(f.video), 50);
    t.x = 300;
    t.y = -60;
    REQUIRE(edit::applyTransformAt(f.tl, f.video, 50, t));
    CHECK(positionKeyFrames(f.clip(f.video)) == std::vector<std::int64_t>{0, 50});
    CHECK(f.clip(f.video).transform.y == 40.0); // the plain value is not used any more

    // Changing only X at a new frame keys Y there too, with the value it has there.
    const double yAt25 = valueAt(f.clip(f.video), param::kY, 25);
    REQUIRE(edit::setValueAt(f.tl, f.video, param::kX, 25, 10.0));
    REQUIRE(animationOf(f.clip(f.video), param::kY)->find(25));
    CHECK(near(animationOf(f.clip(f.video), param::kY)->find(25)->value, yAt25));

    // Curve and removal apply to both.
    REQUIRE(edit::setKeyframeInterpolation(f.tl, f.video, param::kY, 25, Interpolation::Curve));
    CHECK(animationOf(f.clip(f.video), param::kX)->find(25)->interp == Interpolation::Curve);
    REQUIRE(edit::removeKeyframe(f.tl, f.video, param::kX, 25));
    CHECK_FALSE(animationOf(f.clip(f.video), param::kY)->find(25));

    // Clearing the position clears both and keeps what is seen at that frame.
    REQUIRE(edit::clearAnimation(f.tl, f.video, param::kX, 50));
    CHECK_FALSE(animationOf(f.clip(f.video), param::kX));
    CHECK_FALSE(animationOf(f.clip(f.video), param::kY));
    CHECK(f.clip(f.video).transform.x == 300.0);
    CHECK(f.clip(f.video).transform.y == -60.0);

    // Other values stay independent.
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kRotation, {0, 10.0, Interpolation::Linear}));
    CHECK_FALSE(animationOf(f.clip(f.video), param::kX));
}

TEST_CASE("point-to-point move, segment curves and moving keyframes", "[keyframes]")
{
    Fixture f;
    REQUIRE(edit::setValueAt(f.tl, f.video, param::kX, 0, 120.0));
    REQUIRE(edit::createMove(f.tl, f.video, 0, Interpolation::EaseInOut));
    CHECK(positionKeyFrames(f.clip(f.video)) == std::vector<std::int64_t>{0, 99});
    CHECK(animationOf(f.clip(f.video), param::kX)->find(99)->value == 120.0); // starts where it is
    CHECK_FALSE(edit::createMove(f.tl, f.video, 0, Interpolation::Linear));    // only once
    CHECK_FALSE(edit::createMove(f.tl, f.audio, 0, Interpolation::Linear));

    // The end point is moved like any keyframe.
    Transform end = transformAt(f.clip(f.video), 99);
    end.x = 500;
    REQUIRE(edit::applyTransformAt(f.tl, f.video, 99, end));
    CHECK(transformAt(f.clip(f.video), 0).x == 120.0);
    CHECK(transformAt(f.clip(f.video), 99).x == 500.0);

    // Segment curve: before the first key / after the last one, the nearest segment.
    const Animation* x = animationOf(f.clip(f.video), param::kX);
    CHECK(segmentStart(*x, -10) == 0);
    CHECK(segmentStart(*x, 40) == 0);
    CHECK(segmentStart(*x, 99) == 0);
    REQUIRE(edit::setSegmentInterpolation(f.tl, f.video, param::kX, 40, Interpolation::Hold));
    CHECK(animationOf(f.clip(f.video), param::kY)->find(0)->interp == Interpolation::Hold);
    REQUIRE(edit::setAllInterpolation(f.tl, f.video, param::kX, Interpolation::Linear));
    CHECK(animationOf(f.clip(f.video), param::kX)->find(0)->interp == Interpolation::Linear);
    CHECK(animationOf(f.clip(f.video), param::kX)->find(99)->interp == Interpolation::Linear);

    // Moving a keyframe in time moves it for every value keyed at that frame.
    REQUIRE(edit::setKeyframe(f.tl, f.video, param::kRotation, {99, 90.0, Interpolation::Linear}));
    REQUIRE(edit::moveKeyframes(f.tl, f.video, 99, 60));
    CHECK(positionKeyFrames(f.clip(f.video)) == std::vector<std::int64_t>{0, 60});
    CHECK(animationOf(f.clip(f.video), param::kRotation)->find(60));
    CHECK(transformAt(f.clip(f.video), 60).x == 500.0);
    CHECK_FALSE(edit::moveKeyframes(f.tl, f.video, 60, 0)); // a key is already there
    CHECK_FALSE(edit::moveKeyframes(f.tl, f.video, 30, 40)); // nothing at 30
}
