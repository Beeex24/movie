#include "TestMedia.h"

#include "destiny/media/VideoDecoder.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

using namespace destiny;
using namespace destiny::media;
using destiny::test::mediaPath;

namespace {

/// Reads the frame index written by GenerateTestMedia (two gray blocks).
int frameIndex(const RgbaImage& img)
{
    auto level = [&](int x) {
        const double rgb = img.pixel(x, img.height / 2)[0];
        const double y = rgb * 219.0 / 255.0 + 16.0; // full -> limited range
        return static_cast<int>(std::lround((y - 24.0) / 13.0));
    };
    return level(img.width / 4) + 16 * level(img.width * 3 / 4);
}

std::unique_ptr<VideoDecoder> openOrSkip(const char* name)
{
    const auto p = mediaPath(name);
    DESTINY_REQUIRE_MEDIA(p);
    std::string error;
    auto d = VideoDecoder::open(p, &error);
    INFO(error);
    REQUIRE(d);
    return d;
}

int indexAt(VideoDecoder& d, Time t)
{
    std::string error;
    const auto img = d.frameAt(t, 128, 64, &error);
    INFO(error);
    REQUIRE(img);
    return frameIndex(*img);
}

Time frameTime(std::int64_t frame, const FrameRate& rate)
{
    return *frameToTime(frame, rate);
}

} // namespace

TEST_CASE("decoder returns the exact frame for any time (30 fps, B-frames)", "[decoder]")
{
    auto d = openOrSkip("frames_30.mp4");
    const auto rate = FrameRate::fps30();
    CHECK(d->displayWidth() == 128);
    CHECK(d->displayHeight() == 64);
    CHECK_FALSE(d->isStill());

    // Sequential (playback): every frame, and no seeking after the first.
    for (int f = 0; f < 120; ++f) {
        INFO("frame " << f);
        REQUIRE(indexAt(*d, frameTime(f, rate)) == f);
    }
    CHECK(d->stats().seeks == 1);

    // Times inside a frame show that frame; the last tick before the next frame too.
    CHECK(indexAt(*d, Time::fromTicks(frameTime(50, rate).ticks() + 1)) == 50);
    CHECK(indexAt(*d, Time::fromTicks(frameTime(51, rate).ticks() - 1)) == 50);

    // Random access in any order (backwards jumps, across GOPs).
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> pick(0, 119);
    for (int i = 0; i < 60; ++i) {
        const int f = pick(rng);
        INFO("random frame " << f);
        REQUIRE(indexAt(*d, frameTime(f, rate)) == f);
    }

    // Past the end the last frame is held; before 0 shows the first frame.
    CHECK(indexAt(*d, *Time::fromSeconds(60)) == 119);
    CHECK(indexAt(*d, Time::fromTicks(-1000)) == 0);
}

TEST_CASE("decoder is exact for 29.97 fps material", "[decoder]")
{
    auto d = openOrSkip("frames_2997.mp4");
    const auto rate = FrameRate::fps29_97();
    for (int f : {0, 1, 29, 30, 59, 61, 100, 90, 3, 118}) {
        INFO("frame " << f);
        REQUIRE(indexAt(*d, frameTime(f, rate)) == f);
    }
}

TEST_CASE("decoder maps a 30 fps timeline onto 25 fps material", "[decoder]")
{
    auto d = openOrSkip("frames_25.mkv");
    const auto timeline = FrameRate::fps30();
    // Timeline frame t shows source frame floor(t * 25 / 30).
    for (int t = 0; t < 90; ++t) {
        INFO("timeline frame " << t);
        REQUIRE(indexAt(*d, frameTime(t, timeline)) == t * 25 / 30);
    }
}

TEST_CASE("decoder scales and rotates to the requested display size", "[decoder]")
{
    auto rotated = openOrSkip("rotated_90.mp4");
    CHECK(rotated->displayWidth() == 240);
    CHECK(rotated->displayHeight() == 320);
    const auto img = rotated->frameAt(Time::zero(), 120, 160);
    REQUIRE(img);
    CHECK(img->width == 120);
    CHECK(img->height == 160);

    auto image = openOrSkip("image.png");
    CHECK(image->isStill());
    const auto a = image->frameAt(Time::zero());
    const auto b = image->frameAt(*Time::fromSeconds(100), 64, 36);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(a->width == 640);
    CHECK(b->width == 64);

    auto cover = openOrSkip("audio_cover.mp3");
    CHECK(cover->isStill());
    CHECK(cover->frameAt(Time::zero()));
}

TEST_CASE("decoder refuses files without pictures", "[decoder]")
{
    const auto p = mediaPath("audio.flac");
    DESTINY_REQUIRE_MEDIA(p);
    std::string error;
    CHECK_FALSE(VideoDecoder::open(p, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(VideoDecoder::open(mediaPath("broken.mp4"), &error));
}
