#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>

namespace destiny {

/// An exact rational number num/den, always stored normalized
/// (den > 0, gcd(num, den) == 1). Used for frame rates, sample rates,
/// aspect ratios and FFmpeg time bases.
class Rational {
public:
    /// 0/1
    constexpr Rational() noexcept = default;

    /// Returns std::nullopt if den == 0 or normalization would overflow.
    [[nodiscard]] static std::optional<Rational> create(std::int64_t num, std::int64_t den) noexcept;

    [[nodiscard]] constexpr std::int64_t num() const noexcept { return m_num; }
    [[nodiscard]] constexpr std::int64_t den() const noexcept { return m_den; }

    /// For display only. Never use the result for timeline arithmetic.
    [[nodiscard]] double toDouble() const noexcept;
    [[nodiscard]] std::string toString() const; // "30000/1001"

    friend constexpr bool operator==(const Rational&, const Rational&) noexcept = default;
    friend std::strong_ordering operator<=>(const Rational& lhs, const Rational& rhs) noexcept;

private:
    constexpr Rational(std::int64_t num, std::int64_t den) noexcept : m_num(num), m_den(den) {}

    std::int64_t m_num = 0;
    std::int64_t m_den = 1;
};

} // namespace destiny
