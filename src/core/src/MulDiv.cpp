#include "destiny/core/MulDiv.h"

#include <limits>

namespace destiny {
namespace {

using u64 = std::uint64_t;
using i64 = std::int64_t;

struct U128 {
    u64 hi = 0;
    u64 lo = 0;
};

u64 magnitude(i64 v) noexcept
{
    // Well-defined even for INT64_MIN.
    return v < 0 ? (~static_cast<u64>(v) + 1u) : static_cast<u64>(v);
}

U128 mul64x64(u64 a, u64 b) noexcept
{
    const u64 aLo = a & 0xFFFFFFFFu;
    const u64 aHi = a >> 32;
    const u64 bLo = b & 0xFFFFFFFFu;
    const u64 bHi = b >> 32;

    const u64 p0 = aLo * bLo;
    const u64 p1 = aLo * bHi;
    const u64 p2 = aHi * bLo;
    const u64 p3 = aHi * bHi;

    const u64 mid = (p0 >> 32) + (p1 & 0xFFFFFFFFu) + (p2 & 0xFFFFFFFFu);
    U128 r;
    r.lo = (p0 & 0xFFFFFFFFu) | (mid << 32);
    r.hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
    return r;
}

/// Divides a 128-bit value by d. Requires n.hi < d so the quotient fits 64 bits.
void div128by64(U128 n, u64 d, u64& quotient, u64& remainder) noexcept
{
    u64 rem = n.hi;
    u64 q = 0;
    for (int i = 63; i >= 0; --i) {
        const bool carry = (rem >> 63) != 0;
        rem = (rem << 1) | ((n.lo >> i) & 1u);
        q <<= 1;
        if (carry || rem >= d) {
            rem -= d; // wraps correctly because the true value is < 2*d
            q |= 1u;
        }
    }
    quotient = q;
    remainder = rem;
}

std::optional<i64> applySignAndRounding(bool negative, u64 q, u64 rem, u64 divisor,
                                        Rounding rounding) noexcept
{
    if (rem != 0) {
        bool increment = false;
        switch (rounding) {
        case Rounding::Floor: increment = negative; break;
        case Rounding::Ceil: increment = !negative; break;
        case Rounding::Nearest: increment = rem >= divisor - rem; break;
        }
        if (increment) {
            if (q == std::numeric_limits<u64>::max()) {
                return std::nullopt;
            }
            ++q;
        }
    }

    constexpr u64 maxPositive = static_cast<u64>(std::numeric_limits<i64>::max());
    if (negative) {
        if (q > maxPositive + 1u) {
            return std::nullopt;
        }
        if (q == maxPositive + 1u) {
            return std::numeric_limits<i64>::min();
        }
        return -static_cast<i64>(q);
    }
    if (q > maxPositive) {
        return std::nullopt;
    }
    return static_cast<i64>(q);
}

} // namespace

namespace detail {

std::optional<i64> mulDivPortable(i64 a, i64 b, i64 c, Rounding rounding) noexcept
{
    if (c == 0) {
        return std::nullopt;
    }
    const bool negative = ((a < 0) != (b < 0)) != (c < 0) && a != 0 && b != 0;
    const u64 divisor = magnitude(c);
    const U128 product = mul64x64(magnitude(a), magnitude(b));
    if (product.hi >= divisor) {
        return std::nullopt; // quotient would exceed 64 bits
    }
    u64 q = 0;
    u64 rem = 0;
    div128by64(product, divisor, q, rem);
    return applySignAndRounding(negative, q, rem, divisor, rounding);
}

} // namespace detail

std::optional<i64> mulDiv(i64 a, i64 b, i64 c, Rounding rounding) noexcept
{
#if defined(__SIZEOF_INT128__)
    __extension__ typedef unsigned __int128 u128;
    if (c == 0) {
        return std::nullopt;
    }
    const bool negative = ((a < 0) != (b < 0)) != (c < 0) && a != 0 && b != 0;
    const u128 product = static_cast<u128>(magnitude(a)) * magnitude(b);
    const u64 divisor = magnitude(c);
    const u128 q128 = product / divisor;
    if ((q128 >> 64) != 0) {
        return std::nullopt;
    }
    const u64 rem = static_cast<u64>(product % divisor);
    return applySignAndRounding(negative, static_cast<u64>(q128), rem, divisor, rounding);
#else
    return detail::mulDivPortable(a, b, c, rounding);
#endif
}

int compareProducts(i64 a, i64 b, i64 c, i64 d) noexcept
{
    auto signOf = [](i64 x, i64 y) {
        if (x == 0 || y == 0) {
            return 0;
        }
        return ((x < 0) != (y < 0)) ? -1 : 1;
    };
    const int s1 = signOf(a, b);
    const int s2 = signOf(c, d);
    if (s1 != s2) {
        return s1 < s2 ? -1 : 1;
    }
    if (s1 == 0) {
        return 0;
    }
    const U128 p1 = mul64x64(magnitude(a), magnitude(b));
    const U128 p2 = mul64x64(magnitude(c), magnitude(d));
    int magCmp = 0;
    if (p1.hi != p2.hi) {
        magCmp = p1.hi < p2.hi ? -1 : 1;
    } else if (p1.lo != p2.lo) {
        magCmp = p1.lo < p2.lo ? -1 : 1;
    }
    return s1 > 0 ? magCmp : -magCmp;
}

} // namespace destiny
