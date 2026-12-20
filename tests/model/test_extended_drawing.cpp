// Camera phase 1: extended (3D) drawing in the model — switching, values,
// keyframes, validation and the project file.

#include "destiny/model/Animate.h"
#include "destiny/model/History.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

using namespace destiny;
using namespace destiny::model;

namespace {

ClipId addClip(Project& p, ClipKind kind = ClipKind::Text)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.text = "3D";
    c.start = 0;
    c.duration = 60;
    auto& tracks = p.mainScene().timeline.tracks;
    const auto target = std::find_if(tracks.begin(), tracks.end(), [&](const Track& t) {
        return t.kind == trackKindFor(kind);
    });
    REQUIRE(target != tracks.end());
    target->clips.push_back(c);
    return c.id;
}

bool hasPath(const Clip& c, const char* path)
{
    const auto values = animatableValues(c);
    return std::any_of(values.begin(), values.end(), [&](const AnimatableInfo& i) { return i.path == path; });
}

} // namespace

TEST_CASE("switching to extended drawing keeps the placement", "[camera][extended]")
{
    Project p;
    const ClipId id = addClip(p);
    Timeline& tl = p.mainScene().timeline;
    Transform t;
    t.x = 120;
    t.y = -40;
    t.scaleX = 1.5;
    t.scaleY = 0.75;
    t.rotation = 30;
    t.opacity = 0.6;
    REQUIRE(edit::setTransform(tl, id, t));
    REQUIRE(edit::setKeyframe(tl, id, param::kX, {10, 300.0}));

    CHECK(tl.findClip(id)->renderMode == RenderMode::Standard);
    REQUIRE(edit::setRenderMode(tl, id, RenderMode::Extended));
    const Clip& c = *tl.findClip(id);
    CHECK(c.renderMode == RenderMode::Extended);
    CHECK(c.transform == t); // nothing reset
    CHECK(animationOf(c, param::kX) != nullptr);

    // 3D values; then back to standard and again to extended: they come back.
    Transform t3 = transformAt(c, 0);
    t3.z = 500;
    t3.rotationX = 45;
    t3.rotationY = -20;
    t3.scaleZ = 2;
    t3.anchorX = 10;
    t3.anchorY = 20;
    t3.anchorZ = 30;
    REQUIRE(edit::applyTransformAt(tl, id, 0, t3));
    REQUIRE(edit::setRenderMode(tl, id, RenderMode::Standard));
    CHECK(tl.findClip(id)->transform.z == 500);
    REQUIRE(edit::setRenderMode(tl, id, RenderMode::Extended));
    const Transform back = transformAt(*tl.findClip(id), 0);
    CHECK(back.z == 500);
    CHECK(back.rotationX == 45);
    CHECK(back.rotationY == -20);
    CHECK(back.scaleZ == 2);
    CHECK(back.anchorX == 10);
    CHECK(back.anchorY == 20);
    CHECK(back.anchorZ == 30);
}

TEST_CASE("extended drawing is refused for audio and on locked tracks", "[camera][extended]")
{
    Project p;
    const ClipId audio = addClip(p, ClipKind::Audio);
    Timeline& tl = p.mainScene().timeline;
    CHECK_FALSE(edit::setRenderMode(tl, audio, RenderMode::Extended));

    Project q;
    const ClipId text = addClip(q);
    Timeline& tq = q.mainScene().timeline;
    tq.tracks[tq.locate(text)->track].locked = true;
    CHECK_FALSE(edit::setRenderMode(tq, text, RenderMode::Extended));
    CHECK(tq.findClip(text)->renderMode == RenderMode::Standard);
}

TEST_CASE("3D values are validated and animatable", "[camera][extended]")
{
    Project p;
    const ClipId id = addClip(p);
    Timeline& tl = p.mainScene().timeline;
    Transform t;
    t.scaleZ = 0.0;
    CHECK_FALSE(edit::setTransform(tl, id, t));
    t.scaleZ = 1.0;
    t.z = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(edit::setTransform(tl, id, t));
    t.z = 2e6;
    CHECK_FALSE(edit::setTransform(tl, id, t));
    t.z = -900;
    t.rotationX = 720;
    CHECK(edit::setTransform(tl, id, t));
    CHECK(edit::checkTransform(t).empty());

    // The 3D values are offered as animatable only for extended drawing.
    CHECK_FALSE(hasPath(*tl.findClip(id), param::kZ));
    REQUIRE(edit::setRenderMode(tl, id, RenderMode::Extended));
    for (const char* path : {param::kZ, param::kRotationX, param::kRotationY, param::kScaleZ, param::kAnchorX,
                             param::kAnchorY, param::kAnchorZ}) {
        CHECK(hasPath(*tl.findClip(id), path));
        CHECK(isExtendedOnly(path));
    }
    CHECK_FALSE(isExtendedOnly(param::kX));
    CHECK_FALSE(isExtendedOnly(param::kRotation));

    // Keyframes: Z goes from 0 to 1000 over 20 frames; rotation X with ease.
    REQUIRE(edit::setKeyframe(tl, id, param::kZ, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kZ, {20, 1000.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kRotationX, {0, 0.0, Interpolation::EaseInOut}));
    REQUIRE(edit::setKeyframe(tl, id, param::kRotationX, {20, 90.0}));
    const Clip& c = *tl.findClip(id);
    CHECK(transformAt(c, 10).z == 500.0);
    CHECK(transformAt(c, 10).rotationX == 45.0); // ease in-out is symmetric
    CHECK(transformAt(c, 5).rotationX < 22.5);
    CHECK(transformAt(c, 40).z == 1000.0);
    // Scale Z is clamped like the other scales between extreme keyframes.
    REQUIRE(edit::setKeyframe(tl, id, param::kScaleZ, {0, 1.0}));
    CHECK_FALSE(edit::setKeyframe(tl, id, param::kScaleZ, {10, 0.0}));

    // Changing a value at the playhead keys only that value.
    Transform at = transformAt(c, 10);
    at.rotationY = 15;
    REQUIRE(edit::applyTransformAt(tl, id, 10, at));
    CHECK(tl.findClip(id)->transform.rotationY == 15); // not animated: plain value
    CHECK(animationOf(*tl.findClip(id), param::kZ)->keys.size() == 2);
}

TEST_CASE("switching drawing modes is undoable", "[camera][extended]")
{
    Project p;
    const ClipId id = addClip(p);
    History h;
    auto apply = [&](const std::function<EditResult(Timeline&)>& fn) {
        Timeline next = p.mainScene().timeline;
        REQUIRE(fn(next));
        h.execute(std::make_unique<TimelineChangeCommand>("edit", p.mainScene().id, p.mainScene().timeline, next), p);
    };
    apply([&](Timeline& tl) { return edit::setRenderMode(tl, id, RenderMode::Extended); });
    Transform t = p.mainScene().timeline.findClip(id)->transform;
    t.z = 300;
    apply([&](Timeline& tl) { return edit::setTransform(tl, id, t); });
    CHECK(p.mainScene().timeline.findClip(id)->transform.z == 300);
    REQUIRE(h.undo(p));
    CHECK(p.mainScene().timeline.findClip(id)->transform.z == 0);
    CHECK(p.mainScene().timeline.findClip(id)->renderMode == RenderMode::Extended);
    REQUIRE(h.undo(p));
    CHECK(p.mainScene().timeline.findClip(id)->renderMode == RenderMode::Standard);
    REQUIRE(h.redo(p));
    REQUIRE(h.redo(p));
    CHECK(p.mainScene().timeline.findClip(id)->renderMode == RenderMode::Extended);
    CHECK(p.mainScene().timeline.findClip(id)->transform.z == 300);
}

TEST_CASE("extended drawing round trips through the project file", "[camera][extended][serializer]")
{
    Project p;
    const ClipId id = addClip(p);
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setRenderMode(tl, id, RenderMode::Extended));
    Transform t;
    t.x = 12.5;
    t.z = -250.25;
    t.rotationX = 33;
    t.rotationY = -66;
    t.rotation = 99;
    t.scaleZ = 3;
    t.anchorX = -5;
    t.anchorY = 6;
    t.anchorZ = 7;
    REQUIRE(edit::setTransform(tl, id, t));
    REQUIRE(edit::setKeyframe(tl, id, param::kRotationY, {12, 180.0, Interpolation::EaseOut}));

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 18") != std::string::npos);
    CHECK(json.find("\"renderMode\": \"extended\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    const Clip* c = r.data->scenes[0].timeline.findClip(id);
    REQUIRE(c);
    CHECK(c->renderMode == RenderMode::Extended);
    CHECK(c->transform == t);
    REQUIRE(animationOf(*c, param::kRotationY));
    CHECK(animationOf(*c, param::kRotationY)->keys.front().interp == Interpolation::EaseOut);

    // A version 7 file (before 3D): no renderMode, no 3D values -> standard, defaults.
    std::string v7 = json;
    v7.replace(v7.find("\"formatVersion\": 18"), 19, "\"formatVersion\": 7");
    // Rename the new keys (unknown keys are ignored), as if they were absent.
    for (const char* key : {"\"renderMode\"", "\"z\"", "\"scaleZ\""}) {
        const auto at = v7.find(key);
        REQUIRE(at != std::string::npos);
        v7.replace(at, 1, "\"old_");
    }
    const LoadResult old = parseProject(v7, {});
    INFO(old.error);
    REQUIRE(old.data);
    const Clip* oc = old.data->scenes[0].timeline.findClip(id);
    CHECK(oc->renderMode == RenderMode::Standard);
    CHECK(oc->transform.z == 0.0);
    CHECK(oc->transform.scaleZ == 1.0);

    // Broken values are refused with a message instead of drawing garbage.
    std::string bad = json;
    bad.replace(bad.find("\"renderMode\": \"extended\""), 24, "\"renderMode\": \"sideways\"");
    CHECK_FALSE(parseProject(bad, {}).data);
    std::string zeroScale = json;
    zeroScale.replace(zeroScale.find("\"scaleZ\": 3.0"), 13, "\"scaleZ\": 0.0");
    const LoadResult z = parseProject(zeroScale, {});
    CHECK_FALSE(z.data);
    CHECK_FALSE(z.error.empty());
}
