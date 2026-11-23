#include "destiny/core/Timecode.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny;

TEST_CASE("formatTimecode non-drop", "[timecode]")
{
    const auto r30 = FrameRate::fps30();
    CHECK(formatTimecode(Time::zero(), r30) == "00:00:00:00");
    CHECK(formatTimecode(*frameToTime(29, r30), r30) == "00:00:00:29");
    CHECK(formatTimecode(*frameToTime(30, r30), r30) == "00:00:01:00");
    CHECK(formatTimecode(*frameToTime(30 * 3661 + 5, r30), r30) == "01:01:01:05");
    CHECK(formatTimecode(*frameToTime(-1, r30), r30) == "-00:00:00:01");

    const auto r2997 = FrameRate::fps29_97();
    CHECK(formatTimecode(*frameToTime(1799, r2997), r2997) == "00:00:59:29");
    CHECK(formatTimecode(*frameToTime(1800, r2997), r2997) == "00:01:00:00");
}

TEST_CASE("parseTimecode round trip and validation", "[timecode]")
{
    const auto r = FrameRate::fps25();
    for (std::int64_t f : {0, 1, 24, 25, 90'000, 123'456}) {
        const auto t = *frameToTime(f, r);
        const auto parsed = parseTimecode(formatTimecode(t, r), r);
        REQUIRE(parsed);
        CHECK(*parsed == t);
    }
    CHECK(parseTimecode("-00:00:00:01", r) == frameToTime(-1, r));
    CHECK_FALSE(parseTimecode("00:00:00:25", r)); // FF out of range at 25fps
    CHECK_FALSE(parseTimecode("00:60:00:00", r));
    CHECK_FALSE(parseTimecode("00:00:00", r));
    CHECK_FALSE(parseTimecode("00:00:00:00x", r));
    CHECK_FALSE(parseTimecode("aa:00:00:00", r));
    CHECK_FALSE(parseTimecode("", r));
}
