#pragma once

#include "destiny/core/FrameRate.h"
#include "destiny/core/MulDiv.h"
#include "destiny/core/Rational.h"

#include <compare>
#include <cstdint>
#include <optional>

namespace destiny {

/// Engine-wide time value: a signed 64-bit count of ticks.
///
/// One tick is 1/705,600,000 s (the "flick"). This resolution divides evenly
/// into every common frame duration (23.976, 24, 25, 29.97, 30, 48, 50,
/// 59.94, 60, 90, 100, 120 fps) and every common audio sample rate
/// (8k, 16k, 22.05k, 24k, 32k, 44.1k, 48k, 88.2k, 96k, 192k Hz), so those
/// conversions are exact. The int64 range covers about +/-414 years.
///
/// Floating-point seconds are never used for editing arithmetic.
class Time {
public:
    static constexpr std::int64_t kTicksPerSecond = 705'600'000;

    constexpr Time() noexcept = default;
    [[nodiscard]] static constexpr Time fromTicks(std::int64_t ticks) noexcept { return Time(ticks); }
    [[nodiscard]] static constexpr Time zero() noexcept { return Time(0); }
    [[nodiscard]] static std::optional<Time> fromSeconds(std::int64_t seconds) noexcept;

    /// Exact conversion from a value in an arbitrary time base
    /// (e.g. an FFmpeg pts with AVStream::time_base). Rounds to nearest tick.
    [[nodiscard]] static std::optional<Time> fromTimeBase(std::int64_t value, Rational timeBase) noexcept;

    [[nodiscard]] constexpr std::int64_t ticks() const noexcept { return m_ticks; }

    /// Display / UI only.
    [[nodiscard]] double toSecondsApprox() const noexcept;

    /// Converts back to a time base value (e.g. for FFmpeg seeking).
    [[nodiscard]] std::optional<std::int64_t> toTimeBase(Rational timeBase, Rounding rounding) const noexcept;

    friend constexpr auto operator<=>(const Time&, const Time&) noexcept = default;

    /// Checked arithmetic. Overflow yields std::nullopt instead of UB.
    [[nodiscard]] std::optional<Time> checkedAdd(Time other) const noexcept;
    [[nodiscard]] std::optional<Time> checkedSub(Time other) const noexcept;

private:
    constexpr explicit Time(std::int64_t ticks) noexcept : m_ticks(ticks) {}
    std::int64_t m_ticks = 0;
};

// ---------------------------------------------------------------------------
// Frame <-> Time
//
// Contract (holds for every valid FrameRate):
//   timeToFrame(frameToTime(f, r), r) == f
//
// frameToTime returns the first tick that belongs to frame f (ceil), and
// timeToFrame returns the frame that contains the given tick (floor).
// For the common rates listed above, frame start times are exact.
// ---------------------------------------------------------------------------
[[nodiscard]] std::optional<Time> frameToTime(std::int64_t frame, const FrameRate& rate) noexcept;
[[nodiscard]] std::optional<std::int64_t> timeToFrame(Time t, const FrameRate& rate) noexcept;

/// Snaps a time to the start of the frame that contains it.
[[nodiscard]] std::optional<Time> snapToFrame(Time t, const FrameRate& rate) noexcept;

// Audio sample <-> Time (same contract as frames).
[[nodiscard]] std::optional<Time> sampleToTime(std::int64_t sample, std::int64_t sampleRate) noexcept;
[[nodiscard]] std::optional<std::int64_t> timeToSample(Time t, std::int64_t sampleRate) noexcept;

} // namespace destiny
