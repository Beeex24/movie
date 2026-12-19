#include "destiny/model/TimelineEdit.h"
#include "destiny/render/AudioPlan.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;

namespace {

AssetId readyAudio(Project& p, const char* name)
{
    const auto r = p.assets().add(name);
    MediaInfo info;
    info.kind = MediaKind::Audio;
    info.duration = *Time::fromSeconds(60);
    info.audio = AudioStreamInfo{};
    p.assets().setProbeSucceeded(r.id, p.assets().find(r.id)->revision, info);
    return r.id;
}

Clip audioClip(const AssetId& asset, std::int64_t start, std::int64_t dur)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Audio;
    c.asset = asset;
    c.start = start;
    c.duration = dur;
    return c;
}

/// Source that returns the constant value of its asset index.
AudioSource constantSource(const std::vector<AssetId>& assets, std::vector<float> values)
{
    return [assets, values](const AssetId& id, Time, float* out, std::int64_t frames) {
        for (std::size_t i = 0; i < assets.size(); ++i) {
            if (assets[i] == id) {
                std::fill(out, out + frames * 2, values[i]);
                return true;
            }
        }
        return false;
    };
}

} // namespace

TEST_CASE("audio timeline: muted tracks, disabled clips, gains", "[audio-plan]")
{
    Project p; // 30 fps, 48 kHz; tracks V1 V2 A1 A2
    Timeline& tl = p.mainScene().timeline;
    const auto a = readyAudio(p, "a.wav");
    const auto b = readyAudio(p, "b.wav");
    Clip ca = audioClip(a, 30, 60);
    ca.volume = 0.5;
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, ca, {}));
    REQUIRE(edit::insertClip(tl, tl.tracks[3].id, audioClip(b, 0, 30), {}));
    REQUIRE(edit::setTrackVolume(tl, tl.tracks[2].id, 2.0));

    AudioTimeline at = buildAudioTimeline(p);
    REQUIRE(at.clips.size() == 2);
    CHECK(at.sampleRate == 48000);
    CHECK(at.clips[0].gain == 1.0); // 0.5 x 2.0
    CHECK(at.clips[0].start == *Time::fromSeconds(1));
    CHECK(at.assetPaths.size() == 2);

    REQUIRE(edit::setTrackMuted(tl, tl.tracks[3].id, true));
    CHECK(buildAudioTimeline(p).clips.size() == 1);
    REQUIRE(edit::setClipEnabled(tl, tl.tracks[2].clips[0].id, false));
    CHECK(buildAudioTimeline(p).clips.empty());
}

TEST_CASE("mixing places clips sample-exactly and sums them", "[audio-plan]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const auto a = readyAudio(p, "a.wav");
    const auto b = readyAudio(p, "b.wav");
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, audioClip(a, 30, 30), {})); // 1.0 s .. 2.0 s
    REQUIRE(edit::insertClip(tl, tl.tracks[3].id, audioClip(b, 45, 60), {})); // 1.5 s .. 3.5 s
    const AudioTimeline at = buildAudioTimeline(p);
    const auto src = constantSource({a, b}, {0.25f, 0.5f});

    std::vector<float> out(4800 * 2);
    // Window 0.95 s .. 1.05 s: clip a starts exactly at sample 48000.
    mixAudio(at, 45600, 4800, out.data(), src);
    CHECK(out[(48000 - 45600 - 1) * 2] == 0.0f);
    CHECK(out[(48000 - 45600) * 2] == 0.25f);
    CHECK(out[(48000 - 45600) * 2 + 1] == 0.25f);

    // At 1.6 s both play: 0.75; at 2.0 s clip a has ended (exclusive end).
    mixAudio(at, 76800, 1, out.data(), src);
    CHECK(out[0] == 0.75f);
    mixAudio(at, 96000, 1, out.data(), src);
    CHECK(out[0] == 0.5f);

    // Loud sums are clamped.
    const auto loud = constantSource({a, b}, {0.8f, 0.8f});
    mixAudio(at, 76800, 1, out.data(), loud);
    CHECK(out[0] == 1.0f);
}

TEST_CASE("source position follows the clip in-point", "[audio-plan]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const auto a = readyAudio(p, "a.wav");
    Clip c = audioClip(a, 30, 30);
    c.sourceIn = *Time::fromSeconds(5);
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, c, {}));
    Time asked = Time::zero();
    mixAudio(buildAudioTimeline(p), 48000 + 4800, 10, std::vector<float>(20).data(),
             [&](const AssetId&, Time t, float*, std::int64_t) {
                 asked = t;
                 return true;
             });
    CHECK(asked == *sampleToTime(4800, 48000)->checkedAdd(*Time::fromSeconds(5)));
}

TEST_CASE("fades ramp the volume linearly", "[audio-plan]")
{
    AudioClipRef c;
    c.start = *Time::fromSeconds(1);
    c.end = *Time::fromSeconds(3);
    c.fadeIn = *Time::fromSeconds(1);
    c.fadeOut = Time::fromTicks(Time::kTicksPerSecond / 2);
    c.gain = 0.8;
    CHECK(gainAt(c, Time::zero()) == 0.0);
    CHECK(gainAt(c, *Time::fromSeconds(1)) == 0.0);
    CHECK(std::abs(gainAt(c, Time::fromTicks(Time::kTicksPerSecond * 3 / 2)) - 0.4) < 1e-12);
    CHECK(gainAt(c, *Time::fromSeconds(2)) == 0.8);
    CHECK(std::abs(gainAt(c, Time::fromTicks(Time::kTicksPerSecond * 11 / 4)) - 0.4) < 1e-12);
    CHECK(gainAt(c, *Time::fromSeconds(3)) == 0.0);
}
