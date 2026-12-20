// 追加開発 Phase 3 in the engine: expressions, parents, following a path,
// shape outlines (trimming, repeater), Null objects in the frame plan.

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Expression.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Placement.h"
#include "destiny/render/ShapeGeometry.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <thread>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;
using Catch::Approx;

namespace {

ExpressionInput at(double value, double frame, double fps = 30)
{
    ExpressionInput in;
    in.value = value;
    in.localFrame = frame;
    in.fps = fps;
    in.durationFrames = 300;
    in.seed = 1234;
    return in;
}

double run(const std::string& code, const ExpressionInput& in)
{
    const ExpressionResult r = runExpression(code, in);
    INFO(code << " -> " << r.error);
    CHECK(r.error.empty());
    return r.value;
}

void videoTracks(Timeline& tl)
{
    for (int i = 0; i < 4; ++i) {
        REQUIRE(edit::addTrack(tl, TrackKind::Video, 0, "v" + std::to_string(i)));
    }
}

ClipId addText(Timeline& tl, std::size_t track, double x = 0, double y = 0)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = "t";
    c.duration = 120;
    c.transform.x = x;
    c.transform.y = y;
    REQUIRE(edit::insertClip(tl, tl.tracks[track].id, c, {}));
    return c.id;
}

Transform setXYR(Timeline& tl, const ClipId& id, double x, double y, double rot, double scale = 1)
{
    Transform t = tl.findClip(id)->transform;
    t.x = x;
    t.y = y;
    t.rotation = rot;
    t.scaleX = t.scaleY = scale;
    REQUIRE(edit::setTransform(tl, id, t));
    return t;
}

} // namespace

TEST_CASE("expressions: values, time, functions", "[roadmap3]")
{
    CHECK(run("time * 90", at(0, 15)) == Approx(45.0));
    CHECK(run("value + 10", at(5, 0)) == Approx(15.0));
    CHECK(run("frame", at(0, 7)) == Approx(7.0));
    CHECK(run("local a = 3\nreturn a * fps", at(0, 0)) == Approx(90.0));
    CHECK(run("linear(time, 0, 2, 100, 300)", at(0, 30)) == Approx(200.0));
    CHECK(run("linear(0.25, 0, 100)", at(0, 0)) == Approx(25.0));
    CHECK(run("ease(time, 0, 1, 0, 100)", at(0, 15)) == Approx(50.0));
    CHECK(run("clamp(value, 0, 10)", at(25, 0)) == Approx(10.0));
    CHECK(run("sin(pi / 2) + abs(-2) + math.floor(1.7)", at(0, 0)) == Approx(4.0));
    CHECK(run("degreesToRadians(180)", at(0, 0)) == Approx(3.14159265));
    CHECK(run("value > 3", at(5, 0)) == 1.0); // booleans give 1 / 0

    // wiggle: around the value, within the amount, smooth, the same every time.
    double lo = 1e9, hi = -1e9, maxStep = 0, prev = run("wiggle(2, 30)", at(100, 0));
    for (int f = 1; f < 300; ++f) {
        const double v = run("wiggle(2, 30)", at(100, f));
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        maxStep = std::max(maxStep, std::abs(v - prev));
        prev = v;
    }
    CHECK(lo >= 70.0);
    CHECK(hi <= 130.0);
    CHECK(hi - lo > 20.0);
    CHECK(maxStep < 10.0);
    CHECK(run("wiggle(2, 30)", at(100, 42)) == run("wiggle(2, 30)", at(100, 42)));
    ExpressionInput other = at(100, 42);
    other.seed = 999; // another object / value wiggles differently
    CHECK(run("wiggle(2, 30)", other) != run("wiggle(2, 30)", at(100, 42)));

    // random: per frame and call, repeatable.
    const double r1 = run("random()", at(0, 3));
    CHECK(r1 == run("random()", at(0, 3)));
    CHECK(r1 != run("random()", at(0, 4)));
    CHECK(run("random(10, 20)", at(0, 3)) >= 10.0);
    CHECK(run("random() + 0 * random()", at(0, 3)) == r1); // the first call is the same
}

TEST_CASE("expressions: loops and other values", "[roadmap3]")
{
    // Keys at 0 (0) and 30 (100), linear.
    ExpressionInput in = at(100, 45);
    in.keyRange = std::pair<double, double>{0, 30};
    in.valueAtFrame = [](double f) { return std::clamp(f, 0.0, 30.0) / 30.0 * 100.0; };
    CHECK(run("loopOut()", in) == Approx(50.0));               // cycle: 45 -> 15
    CHECK(run("loopOut('pingpong')", in) == Approx(50.0));     // back: 45 -> 15 from the end
    in.localFrame = 40;
    CHECK(run("loopOut('pingpong')", in) == Approx(66.6667).margin(0.01)); // 40 -> 20 back
    CHECK(run("loopOut('offset')", in) == Approx(133.333).margin(0.01));
    CHECK(run("loopOut('continue')", in) == Approx(133.333).margin(0.01));
    in.localFrame = 10;
    CHECK(run("loopOut()", in) == Approx(100.0)); // inside the keys: the value as it is
    in.value = 0;
    in.localFrame = -10;
    CHECK(run("loopIn()", in) == Approx(66.6667).margin(0.01));
    in.localFrame = 0;
    CHECK(run("valueAtTime(0.5)", in) == Approx(50.0));
    in.other = [](const std::string& p) -> std::optional<double> {
        return p == "transform.x" ? std::optional<double>(12.0) : std::nullopt;
    };
    CHECK(run("get('x') * 2", in) == Approx(24.0));
    CHECK_FALSE(runExpression("get('nothing')", in).error.empty());
}

TEST_CASE("expressions: errors, sandbox, limits, threads", "[roadmap3]")
{
    // Errors keep the value and say why.
    for (const char* bad : {"1 +", "nil + 1", "'text'", "1/0", "undefined_function()"}) {
        const ExpressionResult r = runExpression(bad, at(7, 0));
        INFO(bad);
        CHECK_FALSE(r.error.empty());
        CHECK(r.value == 7.0);
    }
    CHECK_FALSE(checkExpression("1 +").empty());
    CHECK(checkExpression("wiggle(1, 2)").empty());
    // No files, no OS, no loading code; the shared table cannot be reached.
    for (const char* escape : {"io.open('x')", "os.time()", "load('return 1')()", "require('os')", "_G.value"}) {
        INFO(escape);
        CHECK_FALSE(runExpression(escape, at(0, 0)).error.empty());
    }
    // Runaway code stops; memory is limited; the next run works again.
    CHECK_FALSE(runExpression("while true do end", at(0, 0)).error.empty());
    CHECK_FALSE(runExpression("local t = {} for i = 1, 1e8 do t[i] = i end return 1", at(0, 0)).error.empty());
    CHECK(run("2 + 2", at(0, 0)) == 4.0);
    // Variables do not leak between runs.
    CHECK(run("leak = 5\nreturn 1", at(0, 0)) == 1.0);
    CHECK_FALSE(runExpression("leak + 1", at(0, 0)).error.empty());
    // Each thread has its own interpreter.
    std::vector<std::thread> threads;
    std::vector<double> results(4);
    for (std::size_t i = 0; i < 4; ++i) {
        threads.emplace_back([&results, i] {
            double sum = 0;
            for (int f = 0; f < 200; ++f) {
                sum += runExpression("wiggle(3, 5) + time", at(0, f)).value;
            }
            results[i] = sum;
        });
    }
    for (auto& t : threads) {
        t.join();
    }
    CHECK(results[0] == results[1]);
    CHECK(results[2] == results[3]);
}

TEST_CASE("expressions in the frame plan", "[roadmap3]")
{
    registerBuiltinEffects();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId id = addText(tl, 0);
    REQUIRE(edit::setExpression(tl, id, param::kRotation, "time * 90"));
    REQUIRE(edit::setExpression(tl, id, param::kX, "value + 100"));
    const Effect blur = makeEffect(*findEffectInfo(effect_type::kBlur));
    REQUIRE(edit::addEffect(tl, id, blur, 0));
    const std::string radius = param::effect(tl.findClip(id)->effects[0].id, "radius");
    REQUIRE(edit::setExpression(tl, id, radius, "time * 10"));
    const FramePlan plan = buildFramePlan(p, 30, 1920, 1080); // 1 s
    REQUIRE(plan.layers.size() == 1);
    CHECK(plan.layers[0].rotation == Approx(90.0));
    CHECK(plan.layers[0].centerX == Approx(960.0 + 100.0));
    CHECK(plan.layers[0].effects[0].value("radius") == Approx(10.0));
    // A failing expression leaves the value as it is.
    REQUIRE(edit::setExpression(tl, id, param::kRotation, "error('x')"));
    CHECK(buildFramePlan(p, 30, 1920, 1080).layers[0].rotation == Approx(0.0));
}

TEST_CASE("parents: placement in the parent's coordinates", "[roadmap3]")
{
    registerBuiltinEffects();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId parent = addText(tl, 0);
    const ClipId child = addText(tl, 1, 100, 0);
    setXYR(tl, parent, 200, 50, 90, 2.0);
    REQUIRE(edit::setParent(tl, child, parent));
    const Transform w = worldTransformAt(tl, *tl.findClip(child), 10, 30);
    // (100, 0) scaled by 2 and turned 90° clockwise = (0, 200), plus the parent.
    CHECK(w.x == Approx(200.0).margin(1e-9));
    CHECK(w.y == Approx(250.0));
    CHECK(w.rotation == Approx(90.0));
    CHECK(w.scaleX == Approx(2.0));
    CHECK(w.opacity == Approx(1.0));
    const Transform pt = parentTransformAt(tl, *tl.findClip(child), 10, 30);
    CHECK(pt.x == Approx(200.0));
    CHECK(pt.rotation == Approx(90.0));
    // A chain: a grandchild follows both.
    const ClipId grand = addText(tl, 2, 10, 0);
    REQUIRE(edit::setParent(tl, grand, child));
    const Transform g = worldTransformAt(tl, *tl.findClip(grand), 10, 30);
    // (10, 0) scaled by the child's 2 and turned by its 90° = (0, 20), from the child at (200, 250).
    CHECK(g.rotation == Approx(90.0));
    CHECK(g.x == Approx(200.0).margin(1e-6));
    CHECK(g.y == Approx(270.0));
    CHECK(g.scaleX == Approx(2.0)); // the child's own scale is 1, its world scale 2
    // The frame plan uses it.
    const FramePlan plan = buildFramePlan(p, 10, 1920, 1080);
    bool found = false;
    for (const Layer& l : plan.layers) {
        if (l.clip == child) {
            found = true;
            CHECK(l.centerX == Approx(960.0 + 200.0).margin(1e-6));
            CHECK(l.centerY == Approx(540.0 + 250.0));
            CHECK(l.rotation == Approx(90.0));
            CHECK(l.textScaleX == Approx(2.0));
        }
    }
    CHECK(found);
    // A parent outside its time holds its last frame; a loop in the file stops.
    Clip* c = nullptr;
    for (auto& t : tl.tracks) {
        for (auto& cl : t.clips) {
            if (cl.id == parent) {
                c = &cl;
            }
        }
    }
    REQUIRE(c);
    c->parent = grand; // a loop (only possible by editing the file)
    const Transform loop = worldTransformAt(tl, *tl.findClip(grand), 10, 30);
    CHECK(std::isfinite(loop.x));
}

TEST_CASE("shape outlines, trimming, repeater", "[roadmap3]")
{
    registerBuiltinEffects();
    const EffectInfo* info = findEffectInfo(effect_type::kShape);
    REQUIRE(info);
    CHECK(info->target == EffectTarget::Generator);
    Effect v = makeEffect(*info);
    // Rectangle 400 x 300: perimeter 1400, starts at the top centre, clockwise.
    ShapePath rect = shapeOutline(v);
    CHECK(rect.closed);
    CHECK(pathLength(rect) == Approx(1400.0));
    PathPoint a = pointAlong(rect, 0.0);
    CHECK(a.x == Approx(0.0));
    CHECK(a.y == Approx(-150.0));
    CHECK(a.angle == Approx(0.0)); // moving right
    a = pointAlong(rect, 0.25); // 350 along: 200 to the corner, 150 down
    CHECK(a.x == Approx(200.0));
    CHECK(a.y == Approx(0.0).margin(1e-9));
    CHECK(a.angle == Approx(90.0));
    CHECK(pointAlong(rect, 1.25).y == Approx(0.0).margin(1e-9)); // wraps
    // Trimming: half of it, one piece; across the start, still one piece.
    auto half = trimShape(rect, 0, 50, 0);
    REQUIRE(half.size() == 1);
    CHECK(pathLength(half[0]) == Approx(700.0));
    CHECK_FALSE(half[0].closed);
    auto across = trimShape(rect, 0, 50, 270); // starts 3/4 around
    REQUIRE(across.size() == 1);
    CHECK(pathLength(across[0]) == Approx(700.0));
    CHECK(trimShape(rect, 0, 100, 45).front().closed);
    CHECK(trimShape(rect, 30, 30, 0).empty());
    // Ellipse, polygon, star, path.
    v.params["shape"] = 1;
    CHECK(pathLength(shapeOutline(v)) == Approx(2 * 3.14159265 * std::sqrt((200.0 * 200 + 150.0 * 150) / 2)).epsilon(0.02));
    v.params["shape"] = 2;
    v.params["sides"] = 4;
    v.params["radius"] = 100;
    CHECK(shapeOutline(v).points.size() == 4);
    CHECK(pathLength(shapeOutline(v)) == Approx(4 * 100 * std::sqrt(2.0)));
    v.params["shape"] = 3;
    CHECK(shapeOutline(v).points.size() == 8);
    v.params["shape"] = 4;
    v.params["smooth"] = 0;
    v.params["vertices"] = 2;
    v.params["p1.x"] = 0;
    v.params["p1.y"] = 0;
    v.params["p2.x"] = 300;
    v.params["p2.y"] = 400;
    const ShapePath line = shapeOutline(v);
    CHECK_FALSE(line.closed);
    CHECK(pathLength(line) == Approx(500.0));
    v.params["smooth"] = 1;
    v.params["vertices"] = 4;
    const ShapePath curve = shapeOutline(v);
    CHECK(curve.points.size() > 40);
    // The curve passes through its points.
    const auto& last = curve.points.back();
    CHECK(last[0] == Approx(v.value("p4.x")));
    // Repeater: each copy moves, turns and scales once more.
    v.params["repeatX"] = 100;
    v.params["repeatY"] = 0;
    v.params["repeatRotation"] = 90;
    v.params["repeatScale"] = 50;
    const auto m2 = repeaterMatrix(v, 2);
    // A point (10, 0): copy 1 = (100 + 0, 5)... copy 2 = step(step(p)).
    const double x1 = 0.5 * 0 * 10 + 100, y1 = 0.5 * 10; // rotate 90° of (10,0) = (0,10), *0.5, +(100,0)
    const double x2 = -0.5 * y1 + 100, y2 = 0.5 * x1;
    CHECK(m2[0] * 10 + m2[4] == Approx(x2));
    CHECK(m2[1] * 10 + m2[5] == Approx(y2));
    v.params["repeatOpacityStart"] = 100;
    v.params["repeatOpacityEnd"] = 0;
    CHECK(repeaterOpacity(v, 0, 5) == Approx(1.0));
    CHECK(repeaterOpacity(v, 4, 5) == Approx(0.0));
    CHECK(repeaterOpacity(v, 2, 5) == Approx(0.5));
}

TEST_CASE("following a shape's path", "[roadmap3]")
{
    registerBuiltinEffects();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    auto shape = edit::makeCustomClip(effect_type::kShape, 120);
    REQUIRE(shape);
    shape->transform.x = 100; // the rectangle is at (100, 0)
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, *shape, {}));
    const ClipId mover = addText(tl, 1, 0, 0);
    PathFollow f;
    f.path = shape->id;
    f.progress = 25;
    REQUIRE(edit::setPathFollow(tl, mover, f));
    Transform w = worldTransformAt(tl, *tl.findClip(mover), 5, 30);
    CHECK(w.x == Approx(300.0));
    CHECK(w.y == Approx(0.0).margin(1e-9));
    CHECK(w.rotation == Approx(0.0)); // not turned unless asked
    f.orient = true;
    REQUIRE(edit::setPathFollow(tl, mover, f));
    w = worldTransformAt(tl, *tl.findClip(mover), 5, 30);
    CHECK(w.rotation == Approx(90.0)); // going down the right edge
    // The progress animates (keyframes, expressions).
    REQUIRE(edit::setKeyframe(tl, mover, param::kPathProgress, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, mover, param::kPathProgress, {100, 100.0}));
    w = worldTransformAt(tl, *tl.findClip(mover), 50, 30);
    CHECK(w.x == Approx(100.0).margin(1e-9)); // half way: the bottom centre
    CHECK(w.y == Approx(150.0));
    // A turned and scaled shape carries the path with it.
    Transform st = tl.findClip(shape->id)->transform;
    st.rotation = 90;
    st.scaleX = st.scaleY = 2;
    REQUIRE(edit::setTransform(tl, shape->id, st));
    w = worldTransformAt(tl, *tl.findClip(mover), 0, 30); // the top centre (0, -150) -> x2, turned
    CHECK(w.x == Approx(100.0 + 300.0));
    CHECK(w.y == Approx(0.0).margin(1e-9));
    // Own X / Y are an offset; the parent is not used while following.
    REQUIRE(edit::setParent(tl, mover, shape->id));
    setXYR(tl, mover, 10, 0, 0);
    w = worldTransformAt(tl, *tl.findClip(mover), 0, 30);
    CHECK(w.x == Approx(410.0));
    // Its shape object gone: back to its own placement.
    REQUIRE(edit::deleteClips(tl, {shape->id}));
    w = worldTransformAt(tl, *tl.findClip(mover), 0, 30);
    CHECK(w.x == Approx(10.0));
}

TEST_CASE("null objects in the frame plan", "[roadmap3]")
{
    registerBuiltinEffects();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    Clip n = edit::makeNullClip(60);
    n.transform.x = -200;
    n.transform.rotation = 30;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, n, {}));
    const ClipId child = addText(tl, 1, 50, 0);
    REQUIRE(edit::setParent(tl, child, n.id));
    const FramePlan plan = buildFramePlan(p, 0, 960, 540);
    REQUIRE(plan.nulls.size() == 1);
    CHECK(plan.nulls[0].clip == n.id);
    CHECK(plan.nulls[0].centerX == Approx(480.0 - 100.0));
    CHECK(plan.nulls[0].rotation == Approx(30.0));
    REQUIRE(plan.layers.size() == 1); // the Null object draws nothing
    CHECK(plan.layers[0].clip == child);
    CHECK(plan.layers[0].rotation == Approx(30.0));
    // Past its end the Null still carries its children (holding its last frame).
    CHECK(buildFramePlan(p, 90, 960, 540).nulls.empty());
}
