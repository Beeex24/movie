#include "TestMedia.h"

#include "destiny/media/AudioDecoder.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace destiny;
using namespace destiny::media;
using destiny::test::mediaPath;

namespace {

/// Expected left value of sample n in the ramp files.
float rampAt(std::int64_t n)
{
    return static_cast<float>(n % 65536) / 65536.0f;
}

std::unique_ptr<AudioDecoder> openOrSkip(const char* name, int rate)
{
    const auto p = mediaPath(name);
    DESTINY_REQUIRE_MEDIA(p);
    std::string error;
    auto d = AudioDecoder::open(p, rate, &error);
    INFO(error);
    REQUIRE(d);
    return d;
}

/// Reads `n` frames at sample `at` and checks every one against the ramp.
void checkSamples(AudioDecoder& d, std::int64_t at, std::int64_t n, float tolerance)
{
    std::vector<float> buf(static_cast<std::size_t>(n * 2));
    REQUIRE(d.read(*sampleToTime(at, 48000), buf.data(), n));
    for (std::int64_t i = 0; i < n; ++i) {
        INFO("sample " << at + i);
        REQUIRE(std::abs(buf[static_cast<std::size_t>(i * 2)] - rampAt(at + i)) <= tolerance);
        REQUIRE(std::abs(buf[static_cast<std::size_t>(i * 2 + 1)] + rampAt(at + i)) <= tolerance);
    }
}

} // namespace

TEST_CASE("audio decoder is sample-exact (wav and flac)", "[audio-decoder]")
{
    for (const char* name : {"audio_ramp.wav", "audio_ramp.flac"}) {
        INFO(name);
        auto d = openOrSkip(name, 48000);
        CHECK(d->sampleRate() == 48000);
        CHECK(d->sourceChannels() == 2);
        const float tol = 1e-4f; // flac stores 24/32-bit integers

        // Sequential playback-sized reads: continuous, one seek in total.
        for (std::int64_t at = 0; at < 48000; at += 1024) {
            checkSamples(*d, at, 1024, tol);
        }
        CHECK(d->stats().seeks == 1);

        // Random access, including backwards jumps.
        std::mt19937 rng(3);
        std::uniform_int_distribution<std::int64_t> pick(0, 48000 * 3 - 2000);
        for (int i = 0; i < 25; ++i) {
            checkSamples(*d, pick(rng), 500, tol);
        }
    }
}

TEST_CASE("audio decoder returns silence outside the media", "[audio-decoder]")
{
    auto d = openOrSkip("audio_ramp.wav", 48000);
    std::vector<float> buf(2000);
    // Straddling the start: 500 frames before 0, then the ramp.
    REQUIRE(d->read(Time::fromTicks(-(*sampleToTime(500, 48000)).ticks()), buf.data(), 1000));
    CHECK(buf[0] == 0.0f);
    CHECK(buf[499 * 2] == 0.0f);
    CHECK(std::abs(buf[600 * 2] - rampAt(100)) < 1e-6f);
    // Straddling the end (3 s = 144000 samples).
    REQUIRE(d->read(*sampleToTime(143500, 48000), buf.data(), 1000));
    CHECK(std::abs(buf[100 * 2] - rampAt(143600)) < 1e-6f);
    CHECK(buf[700 * 2] == 0.0f);
}

TEST_CASE("audio decoder resamples to the project rate", "[audio-decoder]")
{
    // 1 s of 1 kHz mono at 44.1 kHz -> stereo at 48 kHz.
    auto d = openOrSkip("audio_44k_mono.wav", 48000);
    CHECK(d->sampleRate() == 48000);
    std::vector<float> buf(48000 * 2 * 2);
    REQUIRE(d->read(Time::zero(), buf.data(), 48000 * 2));
    // Signal for about one second, then silence; both channels equal (mono source).
    auto nonSilent = [&](std::int64_t from, std::int64_t to) {
        float peak = 0;
        for (std::int64_t i = from; i < to; ++i) {
            peak = std::max(peak, std::abs(buf[static_cast<std::size_t>(i * 2)]));
        }
        return peak;
    };
    CHECK(std::abs(nonSilent(1000, 47000) - 0.125f) < 0.01f); // lavfi sine = 1/8, not attenuated
    CHECK(nonSilent(48500, 96000) == 0.0f);
    CHECK(buf[2000] == buf[2001]);
    // Zero crossings: 1 kHz = 2000 crossings per second.
    int crossings = 0;
    for (std::size_t i = 2; i < 47000 * 2; i += 2) {
        crossings += (buf[i - 2] < 0) != (buf[i] < 0) ? 1 : 0;
    }
    CHECK(std::abs(crossings - 1958) < 30); // ~0.98 s of signal
}

TEST_CASE("waveform peaks", "[audio-decoder]")
{
    const auto p = mediaPath("audio_ramp.wav");
    DESTINY_REQUIRE_MEDIA(p);
    const Waveform w = computeWaveform(p, *Time::fromSeconds(3), 100);
    CHECK(w.binsPerSecond == 100);
    CHECK(w.peaks.size() == 300);
    // The ramp restarts every 65536 samples: peaks rise towards 255 in each period.
    CHECK(w.peaks[0] < 10);
    CHECK(w.peaks[130] > 240);

    std::atomic<bool> cancel{true};
    CHECK(computeWaveform(p, *Time::fromSeconds(3), 100, &cancel).peaks.empty());
    CHECK(computeWaveform(mediaPath("image.png"), *Time::fromSeconds(1), 100).peaks.empty());
}
