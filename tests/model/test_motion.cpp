// 移動方法 (AviUtl-style motion modes) of animated values.

#include "destiny/model/Animate.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using namespace destiny;
using namespace destiny::model;
using Catch::Approx;

namespace {

Animation track(std::initializer_list<std::pair<std::int64_t, double>> ks, MotionMode mode)
{
    Animation a;
    for (const auto& [f, v] : ks) {
        a.set(Keyframe{f, v, Interpolation::Linear});
    }
    a.motion.mode = mode;
    return a;
}

ClipId addClip(Project& p, ClipKind kind = ClipKind::Text, std::int64_t duration = 101)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.duration = duration;
    if (kind == ClipKind::Text) {
        c.renderMode = RenderMode::Extended;
    }
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, c, {}));
    return c.id;
}

} // namespace

TEST_CASE("motion: linear, ease, jump and per-key curves", "[motion]")
{
    Animation a = track({{0, 0.0}, {10, 100.0}, {20, 0.0}}, MotionMode::Linear);
    a.keys[0].interp = Interpolation::Hold; // ignored outside PerKey
    CHECK(a.valueAt(5) == Approx(50.0));
    CHECK(a.valueAt(15) == Approx(50.0));
    CHECK(a.valueAt(-3) == 0.0);
    CHECK(a.valueAt(25) == 0.0);

    a.motion.mode = MotionMode::PerKey;
    CHECK(a.valueAt(5) == 0.0); // the keyframe's own curve (Hold)

    a.motion.mode = MotionMode::Jump;
    CHECK(a.valueAt(9.9) == 0.0);
    CHECK(a.valueAt(10) == 100.0);

    a.motion.mode = MotionMode::EaseInOut;
    CHECK(a.valueAt(5) == Approx(50.0));
    CHECK(a.valueAt(2) < 20.0);
    CHECK(a.valueAt(8) > 80.0);

    // 加速 / 減速 on a straight line.
    a.motion.mode = MotionMode::Linear;
    a.motion.accelerate = true;
    CHECK(a.valueAt(5) == Approx(25.0));
    a.motion.accelerate = false;
    a.motion.decelerate = true;
    CHECK(a.valueAt(5) == Approx(75.0));
    a.motion.accelerate = true;
    CHECK(a.valueAt(5) == Approx(50.0));
    CHECK(a.valueAt(2) < 20.0);
}

TEST_CASE("motion: curve passes through the keyframes, ignoring the middle ones goes straight", "[motion]")
{
    Animation a = track({{0, 0.0}, {10, 100.0}, {20, 0.0}}, MotionMode::Curve);
    for (double f : {0.0, 10.0, 20.0}) {
        CHECK(a.valueAt(f) == a.keys[static_cast<std::size_t>(f / 10)].value);
    }
    CHECK(a.valueAt(5) > 50.0); // bends towards the peak instead of a straight line

    a.motion.mode = MotionMode::IgnoreMiddle;
    CHECK(a.valueAt(10) == Approx(0.0)); // the middle keyframe has no effect
    Animation b = track({{0, 0.0}, {10, 999.0}, {40, 100.0}}, MotionMode::IgnoreMiddle);
    CHECK(b.valueAt(20) == Approx(50.0));
}

TEST_CASE("motion: amount moves at a constant rate from each keyframe", "[motion]")
{
    Animation a = track({{0, 10.0}, {10, 0.0}, {20, 500.0}}, MotionMode::Amount);
    a.motion.amount = 3.0;
    CHECK(a.valueAt(4) == Approx(22.0));
    CHECK(a.valueAt(10) == 0.0); // restarts from the next keyframe's value
    CHECK(a.valueAt(15) == Approx(15.0));
    CHECK(a.valueAt(30) == 500.0);
}

TEST_CASE("motion: random stays between the keyframes and is repeatable", "[motion]")
{
    Animation a = track({{0, 0.0}, {100, 50.0}}, MotionMode::Random);
    a.motion.interval = 5;
    std::set<double> seen;
    for (int f = 0; f <= 100; ++f) {
        const double v = a.valueAt(f);
        CHECK(v >= 0.0);
        CHECK(v <= 50.0);
        seen.insert(v);
        // Steps hold for `interval` frames without gliding.
        if (f % 5 != 0) {
            CHECK(v == a.valueAt(f - 1));
        }
    }
    CHECK(seen.size() > 10);
    CHECK(a.valueAt(0) == 0.0);
    CHECK(a.valueAt(100) == 50.0);
    Animation same = a;
    CHECK(same.valueAt(37) == a.valueAt(37));
    Animation other = a;
    other.motion.seed = 7;
    int differ = 0;
    for (int f = 5; f < 100; f += 5) {
        differ += other.valueAt(f) != a.valueAt(f) ? 1 : 0;
    }
    CHECK(differ > 10);

    // Gliding: continuous, still within the range, ending at the end value.
    a.motion.smooth = true;
    double prev = a.valueAt(0);
    for (double f = 0.5; f <= 100.0; f += 0.5) {
        const double v = a.valueAt(f);
        CHECK(std::abs(v - prev) < 10.0);
        CHECK(v >= 0.0);
        CHECK(v <= 50.0);
        prev = v;
    }
    CHECK(a.valueAt(99.9) == Approx(50.0).margin(0.1));
}

TEST_CASE("motion: repeat goes back and forth, rotate takes the shorter way", "[motion]")
{
    Animation a = track({{0, 0.0}, {100, 10.0}}, MotionMode::Repeat);
    a.motion.interval = 20;
    CHECK(a.valueAt(10) == Approx(5.0));
    CHECK(a.valueAt(20) == Approx(10.0));
    CHECK(a.valueAt(30) == Approx(5.0));
    CHECK(a.valueAt(40) == Approx(0.0));
    CHECK(a.valueAt(99) == Approx(9.5));

    Animation r = track({{0, 350.0}, {10, 10.0}}, MotionMode::Rotate);
    CHECK(r.valueAt(5) == Approx(360.0));
    CHECK(r.valueAt(9.99) == Approx(369.98));
    CHECK(r.valueAt(10) == 10.0); // the keyframe itself (the same angle)
    Animation back = track({{0, 10.0}, {10, 350.0}}, MotionMode::Rotate);
    CHECK(back.valueAt(5) == Approx(0.0));
}

TEST_CASE("motion: interpolated moves at constant speed along the path", "[motion]")
{
    // One value: the middle keyframe's timing is ignored, its value shapes the path.
    Animation a = track({{0, 0.0}, {10, 100.0}, {100, 200.0}}, MotionMode::Interpolated);
    CHECK(a.valueAt(50) == Approx(100.0).margin(0.5));
    CHECK(a.valueAt(25) == Approx(50.0).margin(0.5));

    // X, Y, Z of an object: equal 3D distances in equal times along an L-shaped path.
    Project p;
    const ClipId id = addClip(p);
    Timeline& tl = p.mainScene().timeline;
    for (const auto& [path, values] :
         std::initializer_list<std::pair<const char*, std::array<double, 3>>>{
             {param::kX, {0.0, 300.0, 300.0}}, {param::kY, {0.0, 0.0, 0.0}}, {param::kZ, {0.0, 0.0, 400.0}}}) {
        REQUIRE(edit::setKeyframe(tl, id, path, {0, values[0]}));
        REQUIRE(edit::setKeyframe(tl, id, path, {10, values[1]})); // early: timing is not kept
        REQUIRE(edit::setKeyframe(tl, id, path, {100, values[2]}));
    }
    Motion m;
    m.mode = MotionMode::Interpolated;
    REQUIRE(edit::setMotion(tl, id, param::kX, m)); // Y and Z follow X
    const Clip& c = *tl.findClip(id);
    for (const char* path : {param::kX, param::kY, param::kZ}) {
        CHECK(animationOf(c, path)->motion.mode == MotionMode::Interpolated);
    }
    double prevX = 0, prevZ = 0;
    std::vector<double> steps;
    for (int f = 1; f <= 100; ++f) {
        const Transform t = transformAt(c, f);
        steps.push_back(std::hypot(t.x - prevX, t.z - prevZ));
        prevX = t.x;
        prevZ = t.z;
        CHECK(valueAt(c, param::kX, f) == t.x);
        CHECK(valueAt(c, param::kZ, f) == t.z);
    }
    for (double s : steps) {
        CHECK(s == Approx(steps[50]).epsilon(0.05)); // constant speed (within the arc length table's error)
    }
    CHECK(transformAt(c, 100).x == Approx(300.0));
    CHECK(transformAt(c, 100).z == Approx(400.0));
    // The path goes through the corner point.
    double closest = 1e9;
    for (double f = 0; f <= 100; f += 0.25) {
        const Transform t = transformAt(c, f);
        closest = std::min(closest, std::hypot(t.x - 300.0, t.z));
    }
    CHECK(closest < 1.0);
}

TEST_CASE("motion: setting a motion starts a point-to-point move, new axes join the path", "[motion]")
{
    Project p;
    const ClipId id = addClip(p, ClipKind::Text, 60);
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setValueAt(tl, id, param::kX, 0, 40.0));
    Motion m;
    m.mode = MotionMode::Curve;
    m.decelerate = true;
    REQUIRE(edit::setMotion(tl, id, param::kX, m));
    const Animation* a = animationOf(*tl.findClip(id), param::kX);
    REQUIRE(a);
    REQUIRE(a->keys.size() == 2);
    CHECK(a->keys[0].frame == 0);
    CHECK(a->keys[1].frame == 59);
    CHECK(a->keys[1].value == 40.0);
    CHECK(a->motion == m);
    // Y did not move: it stays plain. Starting to animate it takes X's motion.
    CHECK_FALSE(animationOf(*tl.findClip(id), param::kY));
    REQUIRE(edit::setKeyframe(tl, id, param::kY, {0, 5.0}));
    CHECK(animationOf(*tl.findClip(id), param::kY)->motion == m);
    // Other values keep their own.
    REQUIRE(edit::setKeyframe(tl, id, param::kOpacity, {0, 1.0}));
    CHECK(animationOf(*tl.findClip(id), param::kOpacity)->motion == Motion{});

    Motion bad;
    bad.interval = 0;
    CHECK_FALSE(edit::setMotion(tl, id, param::kX, bad));
    bad = {};
    bad.amount = std::nan("");
    CHECK_FALSE(edit::setMotion(tl, id, param::kX, bad));

    // Clearing the animation keeps the value shown at that frame.
    m.mode = MotionMode::Linear;
    m.decelerate = false;
    REQUIRE(edit::setMotion(tl, id, param::kX, m));
    REQUIRE(edit::setValueAt(tl, id, param::kX, 59, 100.0));
    REQUIRE(edit::clearAnimation(tl, id, param::kX, 30));
    CHECK(tl.findClip(id)->transform.x == Approx(40.0 + 60.0 * 30.0 / 59.0));
}

TEST_CASE("motion: camera position and effect values use motions too", "[motion]")
{
    Project p;
    Clip cam;
    cam.id = Uuid::generate();
    cam.kind = ClipKind::Camera;
    cam.duration = 50;
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, cam, {}));
    REQUIRE(edit::setKeyframe(tl, cam.id, param::kCameraRotationY, {0, 350.0}));
    REQUIRE(edit::setKeyframe(tl, cam.id, param::kCameraRotationY, {10, 10.0}));
    Motion m;
    m.mode = MotionMode::Rotate;
    REQUIRE(edit::setMotion(tl, cam.id, param::kCameraRotationY, m));
    CHECK(cameraSettingsAt(*tl.findClip(cam.id), 5).rotationY == Approx(360.0));
    CHECK(spatialGroup(param::kCameraTargetY) ==
          std::vector<std::string>{param::kCameraTargetX, param::kCameraTargetY, param::kCameraTargetZ});
    CHECK(spatialGroup(param::kOpacity).empty());
}

TEST_CASE("motion: round trip through the project file, older files still load", "[motion][serializer]")
{
    Project p;
    const ClipId id = addClip(p);
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setKeyframe(tl, id, param::kX, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kX, {50, 100.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kOpacity, {0, 1.0}));
    Motion m;
    m.mode = MotionMode::Random;
    m.interval = 3;
    m.seed = 42;
    m.smooth = true;
    m.amount = -2.5;
    m.accelerate = true;
    REQUIRE(edit::setMotion(tl, id, param::kX, m));

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 18") != std::string::npos);
    CHECK(json.find("\"mode\": \"random\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);

    std::string bad = json;
    bad.replace(bad.find("\"random\""), 8, "\"zigzag\"");
    CHECK_FALSE(parseProject(bad, {}).data);
    bad = json;
    bad.replace(bad.find("\"interval\": 3"), 13, "\"interval\": 0");
    CHECK_FALSE(parseProject(bad, {}).data);

    // A format 11 file: animations as plain arrays of keys.
    std::string old = json;
    old.replace(old.find("\"formatVersion\": 18"), 19, "\"formatVersion\": 11");
    const LoadResult o = parseProject(old, {});
    INFO(o.error);
    REQUIRE(o.data);
    CHECK(animationOf(*o.data->scenes[0].timeline.findClip(id), param::kOpacity)->motion == Motion{});
}
