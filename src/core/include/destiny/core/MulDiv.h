#pragma once

#include <cstdint>
#include <optional>

namespace destiny {

/// Rounding mode for integer division.
enum class Rounding {
    Floor,   ///< toward negative infinity
    Ceil,    ///< toward positive infinity
    Nearest, ///< to nearest, ties away from zero
};

/// Computes (a * b) / c with a 128-bit intermediate product, so the
/// multiplication itself never overflows.
///
/// Returns std::nullopt if c == 0 or the final result does not fit int64_t.
/// This is the single primitive used for every time/rate conversion in the
/// engine; correctness here is what keeps the timeline frame-accurate.
[[nodiscard]] std::optional<std::int64_t> mulDiv(std::int64_t a, std::int64_t b, std::int64_t c,
                                                 Rounding rounding) noexcept;

/// Returns the sign (-1, 0, +1) of (a * b) - (c * d), computed exactly.
[[nodiscard]] int compareProducts(std::int64_t a, std::int64_t b, std::int64_t c,
                                  std::int64_t d) noexcept;

namespace detail {
/// Compiler-independent implementation of mulDiv. Always available so the
/// MSVC code path (which has no __int128) can be tested on every platform.
[[nodiscard]] std::optional<std::int64_t> mulDivPortable(std::int64_t a, std::int64_t b,
                                                         std::int64_t c,
                                                         Rounding rounding) noexcept;
} // namespace detail

} // namespace destiny
