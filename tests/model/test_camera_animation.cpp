// Camera phase 6: Smooth and Bezier curves, camera keyframes.

#include "destiny/model/Animate.h"
#include "destiny/model/History.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

using namespace destiny;
using namespace destiny::model;
using Catch::Approx;

namespace {

Animation keys(std::initializer_list<Keyframe> ks)
{
    Animation a;
    for (const Keyframe& k : ks) {
        a.set(k);
    }
    return a;
}

ClipId addCamera(Project& p)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Camera;
    c.duration = 120;
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, c, {}));
    return c.id;
}

} // namespace

TEST_CASE("smooth curves pass through the keyframes without stopping", "[camera][camera-animation][keyframes]")
{
    const Animation up = keys({{0, 0.0, Interpolation::Smooth}, {10, 10.0, Interpolation::Smooth},
                               {20, 0.0, Interpolation::Smooth}});
    CHECK(up.valueAt(0) == 0.0);
    CHECK(up.valueAt(10) == 10.0);
    CHECK(up.valueAt(20) == 0.0);
    // Between: a round top (linear would give 5).
    CHECK(up.valueAt(5) == Approx(6.25));
    // The speed is continuous at the middle keyframe (linear jumps from +1 to -1).
    const double before = (up.valueAt(10) - up.valueAt(9.999)) / 0.001;
    const double after = (up.valueAt(10.001) - up.valueAt(10)) / 0.001;
    CHECK(before == Approx(after).margin(0.01));

    // Evenly rising keyframes: a straight line, like linear.
    const Animation line = keys({{0, 0.0, Interpolation::Smooth}, {10, 10.0, Interpolation::Smooth},
                                 {20, 20.0, Interpolation::Smooth}});
    for (double f : {2.5, 7.0, 13.3, 19.0}) {
        CHECK(line.valueAt(f) == Approx(f));
    }
    // Only two keyframes: a straight line as well.
    const Animation two = keys({{0, 0.0, Interpolation::Smooth}, {8, 4.0}});
    CHECK(two.valueAt(4) == Approx(2.0));
}

TEST_CASE("bezier curves follow their control points", "[camera][camera-animation][keyframes]")
{
    CHECK(validBezier(kDefaultBezier));
    CHECK_FALSE(validBezier({-0.1, 0, 1, 1}));
    CHECK_FALSE(validBezier({0, 0, 1.1, 1}));
    CHECK_FALSE(validBezier({0, 3.5, 1, 1}));
    CHECK(validBezier({0.3, -1.0, 0.7, 2.0}));

    // (0,0)-(1,1) handles on the diagonal: linear.
    for (double t : {0.1, 0.5, 0.9}) {
        CHECK(bezierEase({0.0, 0.0, 1.0, 1.0}, t) == Approx(t).margin(1e-9));
        CHECK(bezierEase({1.0 / 3, 1.0 / 3, 2.0 / 3, 2.0 / 3}, t) == Approx(t).margin(1e-9));
    }
    // CSS "ease" at half time is about 80% of the way.
    CHECK(bezierEase(kDefaultBezier, 0.5) == Approx(0.8024).margin(0.001));
    CHECK(bezierEase(kDefaultBezier, 0.0) == 0.0);
    CHECK(bezierEase(kDefaultBezier, 1.0) == Approx(1.0));
    // Overshoot handles go past the end value before settling.
    double peak = 0.0;
    for (int i = 0; i <= 100; ++i) {
        peak = std::max(peak, bezierEase({0.34, 1.56, 0.64, 1.0}, i / 100.0));
    }
    CHECK(peak > 1.05);

    Keyframe k{0, 100.0, Interpolation::Bezier};
    k.bezier = {0.42, 0.0, 1.0, 1.0}; // ease-in
    const Animation a = keys({k, {10, 200.0}});
    CHECK(a.valueAt(5) < 150.0);
    CHECK(a.valueAt(5) == Approx(100.0 + 100.0 * bezierEase(k.bezier, 0.5)));
}

TEST_CASE("camera values are keyframed and evaluated per frame", "[camera][camera-animation]")
{
    Project p;
    const ClipId id = addCamera(p);
    Timeline& tl = p.mainScene().timeline;

    // The animatable camera values.
    const auto values = animatableValues(*tl.findClip(id));
    for (const char* path : {param::kCameraX, param::kCameraY, param::kCameraZ, param::kCameraRotationX,
                             param::kCameraRotationY, param::kCameraRotationZ, param::kCameraZoom,
                             param::kCameraFocalLength, param::kCameraTargetX, param::kCameraTargetY,
                             param::kCameraTargetZ}) {
        CHECK(std::any_of(values.begin(), values.end(), [&](const AnimatableInfo& i) { return i.path == path; }));
    }

    // A dolly-in with a pan: Z from -1024 to -512, Y rotation 0 -> 30 (ease in-out), zoom 1 -> 2 (bezier).
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZ, {0, -1024.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZ, {60, -512.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraRotationY, {0, 0.0, Interpolation::EaseInOut}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraRotationY, {60, 30.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZoom, {0, 1.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZoom, {60, 2.0}));
    REQUIRE(edit::setKeyframeBezier(tl, id, param::kCameraZoom, 0, {0.0, 0.0, 0.58, 1.0}));
    const Clip& c = *tl.findClip(id);
    CHECK(cameraSettingsAt(c, 0).z == -1024.0);
    CHECK(cameraSettingsAt(c, 30).z == -768.0);
    CHECK(cameraSettingsAt(c, 30).rotationY == Approx(15.0));
    CHECK(cameraSettingsAt(c, 15).rotationY < 7.5);
    CHECK(cameraSettingsAt(c, 30).zoom == Approx(1.0 + bezierEase({0.0, 0.0, 0.58, 1.0}, 0.5)));
    CHECK(cameraSettingsAt(c, 90).z == -512.0); // the last value holds
    CHECK(animationOf(c, param::kCameraZoom)->keys.front().interp == Interpolation::Bezier);

    // Out of range keyframes are refused (zoom 0, focal length 0).
    CHECK_FALSE(edit::setKeyframe(tl, id, param::kCameraZoom, {10, 0.0}));
    CHECK_FALSE(edit::setKeyframe(tl, id, param::kCameraFocalLength, {10, 0.5}));
    CHECK_FALSE(edit::setKeyframeBezier(tl, id, param::kCameraZoom, 0, {1.5, 0, 0, 1}));
    // Camera paths only on cameras.
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.start = 200;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, text, {}));
    CHECK_FALSE(edit::setKeyframe(tl, text.id, param::kCameraX, {0, 1.0}));
}

TEST_CASE("changing camera values at a frame: keyframes where animated", "[camera][camera-animation]")
{
    Project p;
    const ClipId id = addCamera(p);
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraX, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraX, {40, 400.0}));

    CameraSettings at20 = cameraSettingsAt(*tl.findClip(id), 20);
    CHECK(at20.x == 200.0);
    at20.x = 250;   // animated: a keyframe at 20
    at20.y = -60;   // not animated: the plain value
    at20.useTarget = true;
    at20.targetLayers = 2;
    REQUIRE(edit::applyCameraAt(tl, id, 20, at20));
    const Clip& c = *tl.findClip(id);
    CHECK(animationOf(c, param::kCameraX)->keys.size() == 3);
    CHECK(animationOf(c, param::kCameraX)->find(20)->value == 250.0);
    CHECK(c.camera.y == -60.0);
    CHECK_FALSE(animationOf(c, param::kCameraY));
    CHECK(c.camera.useTarget);
    CHECK(c.camera.targetLayers == 2);
    // Invalid settings are refused as a whole.
    CameraSettings bad = at20;
    bad.zoom = 0;
    CHECK_FALSE(edit::applyCameraAt(tl, id, 20, bad));

    // Undo restores the previous keyframes.
    History h;
    const Timeline before = tl;
    Timeline next = tl;
    CameraSettings s = cameraSettingsAt(*next.findClip(id), 10);
    s.x = 999;
    REQUIRE(edit::applyCameraAt(next, id, 10, s));
    h.execute(std::make_unique<TimelineChangeCommand>("cam", p.mainScene().id, tl, next), p);
    CHECK(animationOf(*p.mainScene().timeline.findClip(id), param::kCameraX)->keys.size() == 4);
    REQUIRE(h.undo(p));
    CHECK(p.mainScene().timeline == before);
}

TEST_CASE("smooth and bezier keyframes round trip through the project file", "[camera][camera-animation][serializer]")
{
    Project p;
    const ClipId id = addCamera(p);
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraX, {0, 0.0, Interpolation::Smooth}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraX, {30, 100.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZoom, {0, 1.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kCameraZoom, {30, 3.0}));
    REQUIRE(edit::setKeyframeBezier(tl, id, param::kCameraZoom, 0, {0.34, 1.56, 0.64, 1.0}));

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 11") != std::string::npos);
    CHECK(json.find("\"interp\": \"smooth\"") != std::string::npos);
    CHECK(json.find("\"bezier\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);

    std::string bad = json;
    bad.replace(bad.find("0.34"), 4, "1.34");
    CHECK_FALSE(parseProject(bad, {}).data);
}
