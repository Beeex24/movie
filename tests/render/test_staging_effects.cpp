// Effect phase 6: 画像ループ・RGBずれ・チャンネル分離 and シーンチェンジ (transitions).

#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>

using namespace destiny;
using namespace destiny::render;
using model::Effect;
namespace et = model::effect_type;

namespace {

Effect fx(const char* type, std::initializer_list<std::pair<const char*, double>> values = {})
{
    const model::EffectInfo* info = model::findEffectInfo(type);
    REQUIRE(info);
    Effect e = model::makeEffect(*info);
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

EffectedImage run(const RgbaImage& img, const Effect& e, double seconds = 0)
{
    EffectedImage out;
    out.image = img;
    EffectContext ctx;
    ctx.localSeconds = seconds;
    applyVideoEffects(out, {e}, ctx);
    return out;
}

bool identity(const Effect& e)
{
    return findVideoProcessor(e.type)->isIdentity(e);
}

/// w x h, opaque, red = x * 10, green = y * 10.
RgbaImage coords(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 10);
            p[1] = static_cast<std::uint8_t>(y * 10);
            p[2] = 0;
        }
    }
    return img;
}

/// Transparent canvas with an opaque white pixel at the centre.
RgbaImage dot(int w, int h)
{
    RgbaImage img(w, h, 0, 0, 0, 0);
    std::uint8_t* p = img.pixel(w / 2, h / 2);
    p[0] = p[1] = p[2] = p[3] = 255;
    return img;
}

/// Premultiplied canvas filled with one colour.
RgbaImage flat(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255)
{
    return RgbaImage(w, h, r, g, b, a);
}

const TransitionProcessor& tp(const char* type)
{
    const TransitionProcessor* p = findTransitionProcessor(type);
    REQUIRE(p);
    return *p;
}

} // namespace

TEST_CASE("staging effects and transitions are registered", "[effects][staging-effects]")
{
    for (const char* t : {et::kImageLoop, et::kRgbShift, et::kChannelSplit}) {
        INFO(t);
        REQUIRE(model::findEffectInfo(t));
        CHECK(model::findEffectInfo(t)->category == model::EffectCategory::Staging);
        CHECK(model::findEffectInfo(t)->target == model::EffectTarget::Visual);
        CHECK(model::validateEffectInfo(*model::findEffectInfo(t)).empty());
    }
    int transitions = 0;
    for (const model::EffectInfo* info : model::effectCatalog()) {
        if (info->target != model::EffectTarget::Transition) {
            continue;
        }
        ++transitions;
        INFO(info->type);
        CHECK(findTransitionProcessor(info->type));
        CHECK_FALSE(findVideoProcessor(info->type));
        // Not offered as an effect of any object.
        CHECK_FALSE(info->appliesTo(model::ClipKind::Video));
        CHECK_FALSE(info->appliesTo(model::ClipKind::Text));
        for (const auto& p : info->params) {
            CHECK_FALSE(p.keyframeable());
        }
    }
    CHECK(transitions == 4);
    // Effect chains refuse transitions.
    std::vector<Effect> chain;
    CHECK_FALSE(model::chain::add(chain, model::ClipKind::Video, fx(et::kTransitionCrossfade), 0));
}

TEST_CASE("image loop: tiles, spacing, scrolling over time, fade", "[effects][staging-effects]")
{
    const RgbaImage src = coords(4, 3);
    const EffectedImage three = run(src, fx(et::kImageLoop));
    REQUIRE(three.image.width == 12);
    CHECK(three.image.height == 3);
    for (int x = 0; x < 12; ++x) {
        CHECK(three.image.pixel(x, 1)[0] == src.pixel(x % 4, 1)[0]);
    }
    // Spacing leaves transparent gaps between the copies.
    const EffectedImage gaps = run(src, fx(et::kImageLoop, {{"countX", 2}, {"countY", 2}, {"spacing", 2}}));
    REQUIRE(gaps.image.width == 4 * 2 + 2);
    REQUIRE(gaps.image.height == 3 * 2 + 2);
    CHECK(gaps.image.pixel(4, 0)[3] == 0);
    CHECK(gaps.image.pixel(6, 0)[0] == src.pixel(0, 0)[0]);
    CHECK(gaps.image.pixel(6, 5)[1] == src.pixel(0, 0)[1]); // second row starts at y = 5
    // Speed: after 0.5 s at 2 px/s the pattern moved 1 px to the right (and wraps around).
    const Effect scrolling = fx(et::kImageLoop, {{"speed.x", 2}});
    const EffectedImage moved = run(src, scrolling, 0.5);
    for (int x = 0; x < 12; ++x) {
        CHECK(moved.image.pixel(x, 1)[0] == src.pixel(((x - 1) % 4 + 4) % 4, 1)[0]);
    }
    // Sub-pixel positions blend neighbours (smooth scrolling).
    const EffectedImage half = run(src, scrolling, 0.25);
    CHECK(std::abs(half.image.pixel(2, 1)[0] - (src.pixel(1, 1)[0] + src.pixel(2, 1)[0]) / 2) <= 1);
    // Fade: the outer border becomes transparent, the middle stays.
    const EffectedImage soft = run(coords(20, 20), fx(et::kImageLoop, {{"fade", 5}}));
    CHECK(soft.image.pixel(0, 10)[3] < 40);
    CHECK(soft.image.pixel(30, 10)[3] == 255);
    CHECK(identity(fx(et::kImageLoop, {{"countX", 1}})));
}

TEST_CASE("RGB shift: chosen channels move by the offset, pairs in opposite ways", "[effects][staging-effects]")
{
    const EffectedImage rb = run(dot(5, 5), fx(et::kRgbShift, {{"offset.x", 2}}));
    REQUIRE(rb.image.width == 5 + 4);
    const int c = rb.image.width / 2;
    CHECK(rb.image.pixel(c + 2, 2)[0] == 255); // red to the right
    CHECK(rb.image.pixel(c + 2, 2)[2] == 0);
    CHECK(rb.image.pixel(c - 2, 2)[2] == 255); // blue to the left
    CHECK(rb.image.pixel(c, 2)[1] == 255);     // green stays
    CHECK(rb.image.pixel(c, 2)[0] == 0);
    const EffectedImage gOnly = run(dot(5, 5), fx(et::kRgbShift, {{"channels", 4}, {"offset.x", 0}, {"offset.y", 2}}));
    REQUIRE(gOnly.image.height == 9);
    CHECK(gOnly.image.pixel(gOnly.image.width / 2, 6)[1] == 255);
    CHECK(gOnly.image.pixel(gOnly.image.width / 2, 4)[0] == 255);
    CHECK(run(dot(5, 5), fx(et::kRgbShift, {{"offset.x", 2}, {"strength", 200}})).image.width == 5 + 8);
    CHECK(identity(fx(et::kRgbShift, {{"strength", 0}})));
}

TEST_CASE("channel split: three directions, a row, removed channels", "[effects][staging-effects]")
{
    // Radial, red upwards (−90°), 4 px.
    const EffectedImage radial = run(dot(5, 5), fx(et::kChannelSplit, {{"distance", 4}}));
    const int cx = radial.image.width / 2;
    const int cy = radial.image.height / 2;
    CHECK(radial.image.pixel(cx, cy - 4)[0] == 255);
    CHECK(radial.image.pixel(cx, cy - 4)[1] == 0);
    CHECK(radial.image.pixel(cx, cy)[3] == 0); // nothing left in the middle
    // In a row along 0°: R left, G in place, B right.
    const EffectedImage row = run(dot(5, 5), fx(et::kChannelSplit, {{"layout", 1}, {"angle", 0}, {"distance", 3}}));
    const int rx = row.image.width / 2;
    const int ry = row.image.height / 2;
    CHECK(row.image.pixel(rx - 3, ry)[0] == 255);
    CHECK(row.image.pixel(rx, ry)[1] == 255);
    CHECK(row.image.pixel(rx + 3, ry)[2] == 255);
    // Only red: green and blue are gone (also their coverage).
    const EffectedImage red = run(coords(4, 4), fx(et::kChannelSplit, {{"green", 0}, {"blue", 0}, {"distance", 0}}));
    REQUIRE(red.image.width == 4);
    CHECK(red.image.pixel(2, 2)[0] == 20);
    CHECK(red.image.pixel(2, 2)[1] == 0);
    CHECK(identity(fx(et::kChannelSplit, {{"distance", 0}})));
    CHECK_FALSE(identity(fx(et::kChannelSplit, {{"distance", 0}, {"red", 0}})));
}

TEST_CASE("transitions mix two premultiplied pictures by progress", "[effects][staging-effects]")
{
    const RgbaImage from = flat(20, 10, 200, 0, 0);
    const RgbaImage to = flat(20, 10, 0, 0, 200);
    TransitionContext ctx;
    auto run2 = [&](const char* type, double p, Effect e) {
        RgbaImage out = to;
        tp(type).blend(out, from, p, e, ctx);
        return out;
    };
    // Crossfade: linear, or eased.
    RgbaImage x = run2(et::kTransitionCrossfade, 0.25, fx(et::kTransitionCrossfade));
    CHECK(x.pixel(5, 5)[0] == 150);
    CHECK(x.pixel(5, 5)[2] == 50);
    CHECK(run2(et::kTransitionCrossfade, 0.0, fx(et::kTransitionCrossfade)).pixel(0, 0)[0] == 200);
    CHECK(run2(et::kTransitionCrossfade, 1.0, fx(et::kTransitionCrossfade)).pixel(0, 0)[2] == 200);
    CHECK(run2(et::kTransitionCrossfade, 0.25, fx(et::kTransitionCrossfade, {{"curve", 1}})).pixel(5, 5)[0] > 150);
    // Fade through black: the first half goes to black, the second comes from it.
    const Effect fade = fx(et::kTransitionFade);
    CHECK(run2(et::kTransitionFade, 0.25, fade).pixel(0, 0)[0] == 100);
    CHECK(run2(et::kTransitionFade, 0.25, fade).pixel(0, 0)[2] == 0);
    CHECK(run2(et::kTransitionFade, 0.5, fade).pixel(0, 0)[2] == 0);
    CHECK(run2(et::kTransitionFade, 0.75, fade).pixel(0, 0)[2] == 100);
    // ...through white with a hold in the middle.
    const Effect white = fx(et::kTransitionFade, {{"color", static_cast<double>(0xFFFFFFFFu)}, {"hold", 50}});
    CHECK(run2(et::kTransitionFade, 0.4, white).pixel(0, 0)[1] == 255);
    CHECK(run2(et::kTransitionFade, 0.6, white).pixel(0, 0)[1] == 255);
    // Wipe left to right, hard edge: at 0.5 the left half is the new picture.
    const RgbaImage w = run2(et::kTransitionWipe, 0.5, fx(et::kTransitionWipe, {{"feather", 0}}));
    CHECK(w.pixel(2, 5)[2] == 200);
    CHECK(w.pixel(17, 5)[0] == 200);
    // Feather in project pixels: half-size canvas, half the soft band.
    ctx.scale = 1.0;
    const RgbaImage soft = run2(et::kTransitionWipe, 0.5, fx(et::kTransitionWipe, {{"feather", 10}}));
    int partial = 0;
    for (int i = 0; i < 20; ++i) {
        partial += (soft.pixel(i, 5)[0] > 0 && soft.pixel(i, 5)[2] > 0) ? 1 : 0;
    }
    CHECK(partial >= 6);
    // Masks: the circle starts in the middle; "reverse" from the outside.
    const RgbaImage circle = run2(et::kTransitionMask, 0.3, fx(et::kTransitionMask, {{"softness", 0}}));
    CHECK(circle.pixel(10, 5)[2] == 200);
    CHECK(circle.pixel(0, 0)[0] == 200);
    const RgbaImage outside =
        run2(et::kTransitionMask, 0.3, fx(et::kTransitionMask, {{"softness", 0}, {"reverse", 1}}));
    CHECK(outside.pixel(10, 5)[0] == 200);
    CHECK(outside.pixel(0, 0)[2] == 200);
    // Every pattern: all old at 0, all new at 1.
    for (int pattern = 0; pattern < 7; ++pattern) {
        INFO(pattern);
        const Effect m = fx(et::kTransitionMask, {{"pattern", pattern}});
        const RgbaImage start = run2(et::kTransitionMask, 0.0, m);
        const RgbaImage end = run2(et::kTransitionMask, 1.0, m);
        CHECK(start.pixels == from.pixels);
        CHECK(end.pixels == to.pixels);
    }
    // Random blocks depend on the seed only (same seed, same picture).
    ctx.seed = 1;
    const RgbaImage b1 = run2(et::kTransitionMask, 0.5, fx(et::kTransitionMask, {{"pattern", 5}, {"count", 4}}));
    const RgbaImage b2 = run2(et::kTransitionMask, 0.5, fx(et::kTransitionMask, {{"pattern", 5}, {"count", 4}}));
    CHECK(b1.pixels == b2.pixels);
    ctx.seed = 2;
    CHECK(run2(et::kTransitionMask, 0.5, fx(et::kTransitionMask, {{"pattern", 5}, {"count", 4}})).pixels != b1.pixels);
    // Transparent pictures stay premultiplied-consistent (colour never above alpha).
    RgbaImage clear(4, 4, 0, 0, 0, 0);
    RgbaImage half = flat(4, 4, 100, 100, 100, 100);
    tp(et::kTransitionCrossfade).blend(half, clear, 0.5, fx(et::kTransitionCrossfade), ctx);
    CHECK(half.pixel(0, 0)[3] == 50);
    CHECK(half.pixel(0, 0)[0] == 50);
}

TEST_CASE("frame plan: a transition at the start of a clip uses the previous clip", "[effects][staging-effects]")
{
    model::Project p;
    auto& tl = p.mainScene().timeline;
    model::Clip a;
    a.id = Uuid::generate();
    a.kind = model::ClipKind::Text;
    a.text = "A";
    a.start = 0;
    a.duration = 30;
    model::Clip b = a;
    b.id = Uuid::generate();
    b.text = "B";
    b.start = 30;
    tl.tracks[0].clips = {a, b};
    model::Transition tr;
    tr.effect = fx(et::kTransitionCrossfade);
    tr.duration = 10;
    REQUIRE(model::edit::setTransition(tl, b.id, tr));

    const FramePlan before = buildFramePlan(p, 29, 1920, 1080);
    REQUIRE(before.layers.size() == 1);
    CHECK_FALSE(before.layers[0].transition);
    const FramePlan first = buildFramePlan(p, 30, 1920, 1080);
    REQUIRE(first.layers.size() == 1);
    const Layer& l = first.layers[0];
    CHECK(l.clip == b.id);
    REQUIRE(l.transition);
    CHECK(l.transition->type == et::kTransitionCrossfade);
    REQUIRE(l.transitionFrom.size() == 1);
    CHECK(l.transitionFrom[0].clip == a.id); // A continues past its end
    CHECK(l.transitionFrom[0].text == "A");
    CHECK(std::abs(l.transitionProgress - 0.05) < 1e-12);
    CHECK(std::abs(buildFramePlan(p, 39, 1920, 1080).layers[0].transitionProgress - 0.95) < 1e-12);
    CHECK_FALSE(buildFramePlan(p, 40, 1920, 1080).layers[0].transition);
    CHECK(buildFramePlan(p, 30, 960, 540).canvasScale == 0.5);

    // A gap before the clip: the transition starts from nothing.
    tl.tracks[0].clips[0].duration = 25;
    const FramePlan gap = buildFramePlan(p, 30, 1920, 1080);
    REQUIRE(gap.layers[0].transition);
    CHECK(gap.layers[0].transitionFrom.empty());
    // A disabled previous clip is not used either.
    tl.tracks[0].clips[0].duration = 30;
    tl.tracks[0].clips[0].enabled = false;
    CHECK(buildFramePlan(p, 30, 1920, 1080).layers[0].transitionFrom.empty());
    tl.tracks[0].clips[0].enabled = true;
    // An unknown transition type (newer version) is a hard cut.
    tl.tracks[0].clips[1].transitionIn->effect.type = "vendor.unknown";
    CHECK_FALSE(buildFramePlan(p, 30, 1920, 1080).layers[0].transition);
}

TEST_CASE("frame plan: a video continued past its end holds its last frame", "[effects][staging-effects]")
{
    model::Project p;
    const auto r = p.assets().add("v.mp4");
    MediaInfo info;
    info.kind = MediaKind::Video;
    info.duration = *Time::fromSeconds(2); // 60 frames at 30 fps
    info.video = VideoStreamInfo{};
    info.video->width = 640;
    info.video->height = 360;
    p.assets().setProbeSucceeded(r.id, p.assets().find(r.id)->revision, info);
    auto& tl = p.mainScene().timeline;
    model::Clip a;
    a.id = Uuid::generate();
    a.kind = model::ClipKind::Video;
    a.asset = r.id;
    a.start = 0;
    a.duration = 50;
    a.sourceIn = *frameToTime(5, FrameRate::fps30()); // shows source frames 5..54
    model::Clip b = a;
    b.id = Uuid::generate();
    b.start = 50;
    tl.tracks[0].clips = {a, b};
    model::Transition tr;
    tr.effect = fx(et::kTransitionCrossfade);
    tr.duration = 20;
    REQUIRE(model::edit::setTransition(tl, b.id, tr));
    // Frame 52: A would show source frame 57 (inside the media).
    CHECK(buildFramePlan(p, 52, 960, 540).layers[0].transitionFrom.at(0).sourceTime == *frameToTime(57, FrameRate::fps30()));
    // Frame 65: source frame 70 does not exist: the last one (59) is shown.
    CHECK(buildFramePlan(p, 65, 960, 540).layers[0].transitionFrom.at(0).sourceTime == *frameToTime(59, FrameRate::fps30()));
}

TEST_CASE("staging effects give the same pixels with any number of threads", "[effects][staging-effects]")
{
    const RgbaImage src = coords(25, 20);
    const std::vector<Effect> chain = {fx(et::kImageLoop, {{"speed.x", 13}, {"fade", 3}}), fx(et::kRgbShift),
                                       fx(et::kChannelSplit)};
    const int saved = maxRenderThreads();
    setMaxRenderThreads(1);
    EffectedImage one = run(src, chain[0], 0.37);
    applyVideoEffects(one, {chain[1], chain[2]}, {});
    RgbaImage t1 = flat(64, 48, 10, 20, 30);
    tp(et::kTransitionMask).blend(t1, flat(64, 48, 200, 100, 0), 0.4, fx(et::kTransitionMask, {{"pattern", 6}}), {});
    setMaxRenderThreads(8);
    EffectedImage many = run(src, chain[0], 0.37);
    applyVideoEffects(many, {chain[1], chain[2]}, {});
    RgbaImage t8 = flat(64, 48, 10, 20, 30);
    tp(et::kTransitionMask).blend(t8, flat(64, 48, 200, 100, 0), 0.4, fx(et::kTransitionMask, {{"pattern", 6}}), {});
    setMaxRenderThreads(saved);
    CHECK(one.image.pixels == many.image.pixels);
    CHECK(t1.pixels == t8.pixels);
}
