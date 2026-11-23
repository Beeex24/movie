#pragma once

#include "destiny/core/Rational.h"

#include <cstdint>
#include <optional>
#include <string>

namespace destiny {

/// A validated, strictly positive frame rate in frames per second.
/// NTSC rates are represented exactly (e.g. 30000/1001), never as 29.97.
class FrameRate {
public:
    /// Valid range: 1/1000 fps .. 1000 fps (well below the tick resolution).
    [[nodiscard]] static std::optional<FrameRate> create(std::int64_t num, std::int64_t den) noexcept;
    [[nodiscard]] static std::optional<FrameRate> fromRational(Rational r) noexcept;

    [[nodiscard]] const Rational& rational() const noexcept { return m_rate; }
    [[nodiscard]] std::int64_t num() const noexcept { return m_rate.num(); }
    [[nodiscard]] std::int64_t den() const noexcept { return m_rate.den(); }

    /// Integer "frames per timecode second": 30000/1001 -> 30, 25 -> 25.
    [[nodiscard]] std::int64_t nominalFps() const noexcept;

    /// "29.97 fps", "30 fps" — display only.
    [[nodiscard]] std::string displayName() const;

    friend bool operator==(const FrameRate&, const FrameRate&) noexcept = default;

    // Common presets. These are compile-time valid, so they never fail.
    static FrameRate fps23_976() noexcept;
    static FrameRate fps24() noexcept;
    static FrameRate fps25() noexcept;
    static FrameRate fps29_97() noexcept;
    static FrameRate fps30() noexcept;
    static FrameRate fps50() noexcept;
    static FrameRate fps59_94() noexcept;
    static FrameRate fps60() noexcept;

private:
    explicit FrameRate(Rational r) noexcept : m_rate(r) {}
    Rational m_rate;
};

} // namespace destiny
