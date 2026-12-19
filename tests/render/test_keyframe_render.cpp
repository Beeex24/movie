#include "destiny/model/Animate.h"
#include "destiny/render/AudioPlan.h"
#include "destiny/render/FramePlan.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;

namespace {

model::EditContext ctx()
{
    model::EditContext c;
    c.frameRate = FrameRate::fps30();
    c.assetDuration = [](const AssetId&) { return std::optional<Time>(*Time::fromSeconds(100)); };
    return c;
}

} // namespace

TEST_CASE("frame plan follows animated placement and effect parameters", "[keyframes]")
{
    Project p;
    auto& tl = p.mainScene().timeline;
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.text = "x";
    text.start = 30;
    text.duration = 90;
    Effect blur = makeEffect(*findEffectInfo(effect_type::kBlur));
    text.effects = {blur};
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, text, ctx()));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kX, {0, -400.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kX, {60, 200.0, Interpolation::Hold}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kOpacity, {0, 0.0, Interpolation::EaseIn}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kOpacity, {30, 1.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kRotation, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::kRotation, {60, 720.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::effect(blur.id, "radius"), {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, text.id, param::effect(blur.id, "radius"), {60, 30.0, Interpolation::Linear}));

    auto layerAt = [&](std::int64_t frame) {
        const FramePlan plan = buildFramePlan(p, frame, 1920, 1080);
        REQUIRE(plan.layers.size() == 1);
        return plan.layers[0];
    };
    // Frame 30 = first frame of the clip: fully transparent -> nothing drawn.
    CHECK(buildFramePlan(p, 30, 1920, 1080).layers.empty());

    const Layer l45 = layerAt(45); // local 15
    CHECK(l45.centerX == 960 - 400 + 600 * 15.0 / 60.0);
    CHECK(std::abs(l45.opacity - 0.125) < 1e-12); // ease-in: 0.5^3
    CHECK(l45.rotation == 180.0);                 // several turns are kept (no wrap)
    CHECK(l45.effects[0].value("radius") == 7.5);

    const Layer l100 = layerAt(100); // local 70: after the last x keyframe
    CHECK(l100.centerX == 960 + 200);
    CHECK(l100.opacity == 1.0);
    CHECK(l100.rotation == 720.0);

    // Half-resolution preview scales the animated position too.
    const FramePlan half = buildFramePlan(p, 45, 960, 540);
    CHECK(half.layers[0].centerX == (960 - 400 + 150) / 2.0);
}

TEST_CASE("audio gain follows volume keyframes per sample", "[keyframes]")
{
    Project p;
    auto& tl = p.mainScene().timeline;
    const auto added = p.assets().add("a.wav");
    MediaInfo info;
    info.kind = MediaKind::Audio;
    info.duration = *Time::fromSeconds(60);
    info.audio = AudioStreamInfo{};
    p.assets().setProbeSucceeded(added.id, p.assets().find(added.id)->revision, info);
    const MediaAsset& asset = *p.assets().find(added.id);
    Clip a;
    a.id = Uuid::generate();
    a.kind = ClipKind::Audio;
    a.asset = asset.id;
    a.start = 30; // 1 s
    a.duration = 60;
    Effect volume = makeEffect(*findEffectInfo(effect_type::kVolume));
    volume.params["gain"] = 50;
    a.effects = {volume};
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, a, ctx()));
    REQUIRE(edit::setKeyframe(tl, a.id, param::kVolume, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, a.id, param::kVolume, {30, 2.0, Interpolation::Linear}));

    const AudioTimeline at = buildAudioTimeline(p);
    REQUIRE(at.clips.size() == 1);
    const AudioClipRef& ref = at.clips[0];
    CHECK(ref.gain == 0.5); // the static volume effect
    REQUIRE(ref.curves.size() == 1);
    CHECK(gainAt(ref, *Time::fromSeconds(1)) == 0.0);
    CHECK(std::abs(gainAt(ref, Time::fromTicks(Time::kTicksPerSecond * 5 / 4)) - 0.5 * 0.5) < 1e-9); // 7.5 of 30 frames -> volume 0.5
    CHECK(std::abs(gainAt(ref, Time::fromTicks(Time::kTicksPerSecond * 5 / 2)) - 0.5 * 2.0) < 1e-9);

    // Mixing a constant signal reproduces the ramp sample by sample.
    std::vector<float> out(48000 * 2);
    mixAudio(at, 48000, 48000, out.data(), [](const AssetId&, Time, float* buf, std::int64_t frames) {
        std::fill(buf, buf + frames * 2, 0.25f);
        return true;
    });
    CHECK(out[0] == 0.0f);
    CHECK(std::abs(out[12000 * 2] - 0.25f * 0.5f * 0.5f) < 1e-6f); // 0.25 s: volume 0.5
    CHECK(std::abs(out[6000 * 2] - 0.25f * 0.5f * 0.25f) < 1e-6f); // 0.125 s: volume 0.25
    for (int i = 1; i < 24000; ++i) {
        CHECK(out[static_cast<std::size_t>(i * 2)] >= out[static_cast<std::size_t>((i - 1) * 2)]); // smooth rise
    }

    // A keyframed volume effect works the same way.
    REQUIRE(edit::setKeyframe(tl, a.id, param::effect(volume.id, "gain"), {0, 100.0, Interpolation::Hold}));
    REQUIRE(edit::setKeyframe(tl, a.id, param::effect(volume.id, "gain"), {30, 0.0, Interpolation::Hold}));
    const AudioTimeline at2 = buildAudioTimeline(p);
    CHECK(at2.clips[0].curves.size() == 2);
    CHECK(at2.clips[0].gain == 1.0);
    CHECK(gainAt(at2.clips[0], Time::fromTicks(Time::kTicksPerSecond * 5 / 2)) == 0.0);
}
