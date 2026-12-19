#include "destiny/core/Time.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <limits>

using namespace destiny;

TEST_CASE("Tick resolution divides common frame and sample rates exactly", "[time]")
{
    const auto rate = GENERATE(FrameRate::fps23_976(), FrameRate::fps24(), FrameRate::fps25(),
                               FrameRate::fps29_97(), FrameRate::fps30(), FrameRate::fps50(),
                               FrameRate::fps59_94(), FrameRate::fps60());
    // ticks per frame = TPS * den / num must be an integer.
    CHECK((Time::kTicksPerSecond * rate.den()) % rate.num() == 0);

    const std::int64_t sampleRate =
        GENERATE(8000, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 192000);
    CHECK(Time::kTicksPerSecond % sampleRate == 0);
}

TEST_CASE("frameToTime / timeToFrame exact values", "[time]")
{
    const auto r = FrameRate::fps29_97();
    CHECK(frameToTime(0, r)->ticks() == 0);
    CHECK(frameToTime(1, r)->ticks() == 23'543'520); // 705600000 * 1001 / 30000
    CHECK(frameToTime(30000, r)->ticks() == Time::kTicksPerSecond * 1001);
    CHECK(timeToFrame(Time::fromTicks(23'543'519), r) == 0);
    CHECK(timeToFrame(Time::fromTicks(23'543'520), r) == 1);
    CHECK(timeToFrame(Time::fromTicks(-1), r) == -1);
    CHECK(frameToTime(60, FrameRate::fps60())->ticks() == Time::kTicksPerSecond);
}

TEST_CASE("frame round trip holds for common and odd rates", "[time]")
{
    const auto rate = GENERATE(FrameRate::fps23_976(), FrameRate::fps29_97(), FrameRate::fps60(),
                               *FrameRate::create(30000, 1003), *FrameRate::create(7, 3),
                               *FrameRate::create(1000, 1), *FrameRate::create(1, 1000));
    for (std::int64_t f : {std::int64_t{0}, std::int64_t{1}, std::int64_t{-1}, std::int64_t{2},
                           std::int64_t{1799}, std::int64_t{107892}, std::int64_t{-55555},
                           std::int64_t{10'000'000}}) {
        const auto t = frameToTime(f, rate);
        REQUIRE(t);
        CHECK(timeToFrame(*t, rate) == f);
        // The tick just before a frame's start belongs to the previous frame.
        CHECK(timeToFrame(Time::fromTicks(t->ticks() - 1), rate) == f - 1);
    }
}

TEST_CASE("snapToFrame moves to the containing frame's start", "[time]")
{
    const auto r = FrameRate::fps30();
    const auto f10 = *frameToTime(10, r);
    CHECK(snapToFrame(Time::fromTicks(f10.ticks() + 5), r) == f10);
    CHECK(snapToFrame(f10, r) == f10);
}

TEST_CASE("audio samples convert exactly", "[time]")
{
    CHECK(sampleToTime(48000, 48000)->ticks() == Time::kTicksPerSecond);
    CHECK(sampleToTime(1, 44100)->ticks() == 16000);
    CHECK(timeToSample(Time::fromTicks(15999), 44100) == 0);
    CHECK(timeToSample(Time::fromTicks(16000), 44100) == 1);
    CHECK_FALSE(sampleToTime(1, 0));
}

TEST_CASE("FFmpeg time base conversion", "[time]")
{
    const auto tb90k = *Rational::create(1, 90000); // MPEG-TS / MP4 typical
    const auto t = Time::fromTimeBase(90000, tb90k);
    REQUIRE(t);
    CHECK(t->ticks() == Time::kTicksPerSecond);
    CHECK(t->toTimeBase(tb90k, Rounding::Floor) == 90000);

    const auto tb = *Rational::create(1001, 30000);
    CHECK(Time::fromTimeBase(1, tb)->ticks() == frameToTime(1, FrameRate::fps29_97())->ticks());
    CHECK_FALSE(Time::fromTimeBase(1, *Rational::create(-1, 2)));
}

TEST_CASE("checked arithmetic detects overflow", "[time]")
{
    const auto maxT = Time::fromTicks(std::numeric_limits<std::int64_t>::max());
    const auto minT = Time::fromTicks(std::numeric_limits<std::int64_t>::min());
    CHECK_FALSE(maxT.checkedAdd(Time::fromTicks(1)));
    CHECK_FALSE(minT.checkedSub(Time::fromTicks(1)));
    CHECK(Time::fromTicks(5).checkedSub(Time::fromTicks(7))->ticks() == -2);
    CHECK(Time::fromSeconds(2)->ticks() == 2 * Time::kTicksPerSecond);
    CHECK(Time::fromTicks(1) < Time::fromTicks(2));
}
