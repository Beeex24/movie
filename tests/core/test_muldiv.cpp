#include "destiny/core/MulDiv.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <limits>
#include <random>

using destiny::Rounding;
using destiny::mulDiv;
using destiny::detail::mulDivPortable;

namespace {
constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
} // namespace

TEST_CASE("mulDiv basic rounding", "[muldiv]")
{
    CHECK(mulDiv(7, 1, 2, Rounding::Floor) == 3);
    CHECK(mulDiv(7, 1, 2, Rounding::Ceil) == 4);
    CHECK(mulDiv(7, 1, 2, Rounding::Nearest) == 4);
    CHECK(mulDiv(-7, 1, 2, Rounding::Floor) == -4);
    CHECK(mulDiv(-7, 1, 2, Rounding::Ceil) == -3);
    CHECK(mulDiv(-7, 1, 2, Rounding::Nearest) == -4); // ties away from zero
    CHECK(mulDiv(5, 1, 3, Rounding::Nearest) == 2);
    CHECK(mulDiv(4, 1, 3, Rounding::Nearest) == 1);
    CHECK(mulDiv(6, 1, 3, Rounding::Ceil) == 2); // exact: no rounding
    CHECK(mulDiv(7, 1, -2, Rounding::Floor) == -4);
    CHECK(mulDiv(0, -5, 3, Rounding::Floor) == 0);
}

TEST_CASE("mulDiv handles 128-bit intermediates", "[muldiv]")
{
    // (2^62 * 6) / 3 == 2^63 overflows; (2^62 * 3) / 6 == 2^61 fits.
    const std::int64_t p62 = std::int64_t{1} << 62;
    CHECK_FALSE(mulDiv(p62, 6, 3, Rounding::Floor).has_value());
    CHECK(mulDiv(p62, 3, 6, Rounding::Floor) == (std::int64_t{1} << 61));
    CHECK(mulDiv(kMax, kMax, kMax, Rounding::Floor) == kMax);
    CHECK(mulDiv(kMin, 1, 1, Rounding::Floor) == kMin);
    CHECK_FALSE(mulDiv(kMin, -1, 1, Rounding::Floor).has_value());
}

TEST_CASE("mulDiv rejects division by zero", "[muldiv]")
{
    CHECK_FALSE(mulDiv(1, 1, 0, Rounding::Floor).has_value());
    CHECK_FALSE(mulDivPortable(1, 1, 0, Rounding::Floor).has_value());
}

TEST_CASE("portable mulDiv matches native implementation", "[muldiv]")
{
    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<std::int64_t> any(kMin, kMax);
    std::uniform_int_distribution<std::int64_t> small(-1'000'000'000, 1'000'000'000);
    const auto rounding = GENERATE(Rounding::Floor, Rounding::Ceil, Rounding::Nearest);

    for (int i = 0; i < 20000; ++i) {
        const std::int64_t a = (i % 2) ? any(rng) : small(rng);
        const std::int64_t b = (i % 3) ? small(rng) : any(rng);
        std::int64_t c = (i % 5) ? small(rng) : any(rng);
        if (c == 0) {
            c = 1;
        }
        REQUIRE(mulDiv(a, b, c, rounding) == mulDivPortable(a, b, c, rounding));
    }
}

TEST_CASE("compareProducts is exact", "[muldiv]")
{
    CHECK(destiny::compareProducts(2, 3, 3, 2) == 0);
    CHECK(destiny::compareProducts(kMax, kMax, kMax, kMax - 1) == 1);
    CHECK(destiny::compareProducts(-1, 5, 1, -4) == -1);
    CHECK(destiny::compareProducts(0, 5, 1, -4) == 1);
    CHECK(destiny::compareProducts(kMin, 1, kMin, 1) == 0);
}
