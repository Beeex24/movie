#include "../media/TestMedia.h"

#include "AppSession.h"
#include "audio/AudioEngine.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "media/WaveformCache.h"
#include "playback/PlaybackController.h"
#include "timeline/TimelineController.h"

#include "destiny/render/AudioPlan.h"

#include <QApplication>
#include <QElapsedTimer>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

void sleepMs(int ms)
{
    waitUntil([] { return false; }, ms);
}

model::AssetId importReady(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    return s.library().assets().back().id;
}

float rampAt(std::int64_t n)
{
    return static_cast<float>(n % 65536) / 65536.0f;
}

float peak(const std::vector<float>& buf)
{
    float p = 0;
    for (float v : buf) {
        p = std::max(p, std::abs(v));
    }
    return p;
}

std::vector<float> renderTimeline(AppSession& s, AudioEngine& engine, std::int64_t start, std::int64_t frames)
{
    engine.setTimeline(std::make_shared<render::AudioTimeline>(render::buildAudioTimeline(s.project())));
    std::vector<float> buf(static_cast<std::size_t>(frames * 2));
    engine.render(start, frames, buf.data());
    return buf;
}

} // namespace

TEST_CASE("engine renders timeline audio sample-exactly", "[audio-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("audio_ramp.wav"));
    AppSession s; // 30 fps, 48 kHz
    const auto ramp = importReady(s, "audio_ramp.wav");
    auto& tc = s.timelineController();
    REQUIRE(tc.placeAssets({ramp}, s.timeline().tracks[2].id, 30)); // starts at 1.0 s = sample 48000
    AudioEngine engine;

    auto buf = renderTimeline(s, engine, 44000, 8000);
    for (std::int64_t i = 0; i < 8000; ++i) {
        const std::int64_t sample = 44000 + i;
        const float expected = sample < 48000 ? 0.0f : rampAt(sample - 48000);
        INFO("sample " << sample);
        REQUIRE(std::abs(buf[static_cast<std::size_t>(i * 2)] - expected) < 1e-6f);
        REQUIRE(std::abs(buf[static_cast<std::size_t>(i * 2 + 1)] + expected) < 1e-6f);
    }

    // Trimming the start by 15 frames (0.5 s) shifts the source by 24000 samples.
    const auto id = s.timeline().tracks[2].clips[0].id;
    REQUIRE(tc.trimClip(id, true, 45));
    buf = renderTimeline(s, engine, 72000, 100);
    CHECK(buf[0] == rampAt(24000));
    CHECK(buf[99 * 2] == rampAt(24099));
}

TEST_CASE("linked audio, mute, disable and volume affect what is heard", "[audio-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession s;
    const auto video = importReady(s, "video_ntsc.mp4"); // 440 Hz sine with the video
    auto& tc = s.timelineController();
    REQUIRE(tc.placeAssets({video}, s.timeline().tracks[0].id, 0));
    AudioEngine engine;
    const std::int64_t at = 12000; // 0.25 s, inside the clip
    // The test file's stereo audio was made by `ffmpeg -ac 2`, which applies
    // FFmpeg's -3 dB mono->stereo rule: 0.125 x 0.707 ~ 0.09 (+ AAC overshoot).
    const float full = peak(renderTimeline(s, engine, at, 4800));
    CHECK(full > 0.08f);
    CHECK(full < 0.11f);

    const auto audioClip = s.timeline().tracks[2].clips[0].id;
    const auto audioTrack = s.timeline().tracks[2].id;
    REQUIRE(s.editTimeline(QStringLiteral("v"), [&](model::Timeline& tl) { return model::edit::setVolume(tl, audioClip, 0.5); }));
    CHECK(std::abs(peak(renderTimeline(s, engine, at, 4800)) - full * 0.5f) < 0.005f);
    REQUIRE(s.editTimeline(QStringLiteral("v"), [&](model::Timeline& tl) { return model::edit::setTrackVolume(tl, audioTrack, 2.0); }));
    CHECK(std::abs(peak(renderTimeline(s, engine, at, 4800)) - full) < 0.005f);

    REQUIRE(tc.setTrackMuted(audioTrack, true));
    CHECK(peak(renderTimeline(s, engine, at, 4800)) == 0.0f);
    REQUIRE(tc.setTrackMuted(audioTrack, false));
    REQUIRE(s.editTimeline(QStringLiteral("d"), [&](model::Timeline& tl) { return model::edit::setClipEnabled(tl, audioClip, false); }));
    CHECK(peak(renderTimeline(s, engine, at, 4800)) == 0.0f);
}

TEST_CASE("the audio clock runs in real time on the null device", "[audio-ui]")
{
    AppSession s;
    AudioEngine engine;
    engine.setTimeline(std::make_shared<render::AudioTimeline>(render::buildAudioTimeline(s.project())));
    REQUIRE(engine.start(48000));
    CHECK(engine.isRunning());
    QElapsedTimer t;
    t.start();
    sleepMs(400);
    const double expected = 48000.0 + static_cast<double>(t.elapsed()) * 48.0;
    const auto pos = engine.positionSamples();
    INFO("position " << pos << " expected ~" << expected);
    CHECK(std::abs(static_cast<double>(pos) - expected) < 48.0 * 120); // within 120 ms (device periods)
    engine.stop();
    const auto stopped = engine.positionSamples();
    sleepMs(100);
    CHECK(engine.positionSamples() == stopped);
    CHECK(engine.underruns() < 3);
}

TEST_CASE("playback follows the audio clock", "[audio-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("audio_ramp.wav"));
    AppSession s;
    const auto ramp = importReady(s, "audio_ramp.wav");
    auto& tc = s.timelineController();
    REQUIRE(tc.placeAssets({ramp}, s.timeline().tracks[2].id, 0)); // 3 s = 90 frames
    auto& pb = s.playback();
    tc.setPlayhead(15);
    pb.play();
    REQUIRE(pb.isPlaying());
    CHECK(pb.usingAudioClock());
    QElapsedTimer t;
    t.start();
    sleepMs(400);
    const double expected = 15 + static_cast<double>(t.elapsed()) * 30.0 / 1000.0;
    CHECK(std::abs(static_cast<double>(tc.playhead()) - expected) <= 5.0);

    // Scrubbing while playing restarts the audio there.
    tc.setPlayhead(60);
    sleepMs(50);
    CHECK(tc.playhead() >= 60);
    CHECK(tc.playhead() < 66);
    pb.pause();
    CHECK_FALSE(pb.audio().isRunning());

    // Waveform of the imported audio is available for the timeline.
    const auto* wf = s.waveforms().get(ramp);
    REQUIRE(wf);
    CHECK(wf->peaks.size() == 300);
}
