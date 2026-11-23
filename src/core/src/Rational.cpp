#include "destiny/core/Rational.h"

#include "destiny/core/MulDiv.h"

#include <limits>
#include <numeric>

namespace destiny {

std::optional<Rational> Rational::create(std::int64_t num, std::int64_t den) noexcept
{
    if (den == 0) {
        return std::nullopt;
    }
    // Negating INT64_MIN is undefined; reject it rather than silently misbehave.
    constexpr auto minValue = std::numeric_limits<std::int64_t>::min();
    if (num == minValue || den == minValue) {
        return std::nullopt;
    }
    if (den < 0) {
        num = -num;
        den = -den;
    }
    const std::int64_t g = std::gcd(num, den);
    if (g > 1) {
        num /= g;
        den /= g;
    }
    return Rational(num, den);
}

double Rational::toDouble() const noexcept
{
    return static_cast<double>(m_num) / static_cast<double>(m_den);
}

std::string Rational::toString() const
{
    return std::to_string(m_num) + "/" + std::to_string(m_den);
}

std::strong_ordering operator<=>(const Rational& lhs, const Rational& rhs) noexcept
{
    // Denominators are positive, so a/b <=> c/d  ==  a*d <=> c*b.
    const int cmp = compareProducts(lhs.m_num, rhs.m_den, rhs.m_num, lhs.m_den);
    if (cmp < 0) {
        return std::strong_ordering::less;
    }
    if (cmp > 0) {
        return std::strong_ordering::greater;
    }
    return std::strong_ordering::equal;
}

} // namespace destiny
