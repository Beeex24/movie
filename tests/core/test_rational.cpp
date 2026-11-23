#include "destiny/core/FrameRate.h"
#include "destiny/core/Rational.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using destiny::FrameRate;
using destiny::Rational;

TEST_CASE("Rational normalizes", "[rational]")
{
    const auto r = Rational::create(60000, 2002);
    REQUIRE(r);
    CHECK(r->num() == 30000);
    CHECK(r->den() == 1001);

    const auto neg = Rational::create(3, -6);
    REQUIRE(neg);
    CHECK(neg->num() == -1);
    CHECK(neg->den() == 2);

    CHECK_FALSE(Rational::create(1, 0));
    CHECK_FALSE(Rational::create(std::numeric_limits<std::int64_t>::min(), 1));
    CHECK(Rational::create(0, 5)->den() == 1);
}

TEST_CASE("Rational ordering is exact", "[rational]")
{
    const auto a = *Rational::create(30000, 1001);
    const auto b = *Rational::create(30, 1);
    CHECK(a < b);
    CHECK(b > a);
    CHECK(*Rational::create(2, 4) == *Rational::create(1, 2));
    // Values that differ by far less than double precision.
    const auto big1 = *Rational::create(std::numeric_limits<std::int64_t>::max(), 3);
    const auto big2 = *Rational::create(std::numeric_limits<std::int64_t>::max() - 1, 3);
    CHECK(big2 < big1);
}

TEST_CASE("FrameRate validation and presets", "[framerate]")
{
    CHECK_FALSE(FrameRate::create(0, 1));
    CHECK_FALSE(FrameRate::create(-30, 1));
    CHECK_FALSE(FrameRate::create(1001, 1));  // > 1000 fps
    CHECK_FALSE(FrameRate::create(1, 1001));  // < 1/1000 fps
    CHECK(FrameRate::create(1, 1000));
    CHECK(FrameRate::create(1000, 1));

    CHECK(FrameRate::fps29_97().num() == 30000);
    CHECK(FrameRate::fps29_97().den() == 1001);
    CHECK(FrameRate::fps29_97().nominalFps() == 30);
    CHECK(FrameRate::fps23_976().nominalFps() == 24);
    CHECK(FrameRate::fps59_94().nominalFps() == 60);
    CHECK(FrameRate::fps25().nominalFps() == 25);
    CHECK(FrameRate::fps30().displayName() == "30 fps");
    CHECK(FrameRate::fps29_97().displayName() == "29.97 fps");
    CHECK(*FrameRate::create(60, 2) == FrameRate::fps30());
}
