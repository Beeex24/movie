#include "destiny/core/Time.h"

#include "destiny/core/MulDiv.h"

#include <limits>

namespace destiny {

namespace {
constexpr std::int64_t kTps = Time::kTicksPerSecond;
} // namespace

std::optional<Time> Time::fromSeconds(std::int64_t seconds) noexcept
{
    const auto t = mulDiv(seconds, kTps, 1, Rounding::Floor);
    if (!t) {
        return std::nullopt;
    }
    return Time(*t);
}

std::optional<Time> Time::fromTimeBase(std::int64_t value, Rational timeBase) noexcept
{
    if (timeBase.num() <= 0) {
        return std::nullopt;
    }
    // ticks = value * tb.num * TPS / tb.den
    const auto scaled = mulDiv(timeBase.num(), kTps, 1, Rounding::Floor);
    if (!scaled) {
        return std::nullopt;
    }
    const auto t = mulDiv(value, *scaled, timeBase.den(), Rounding::Nearest);
    if (!t) {
        return std::nullopt;
    }
    return Time(*t);
}

double Time::toSecondsApprox() const noexcept
{
    return static_cast<double>(m_ticks) / static_cast<double>(kTps);
}

std::optional<std::int64_t> Time::toTimeBase(Rational timeBase, Rounding rounding) const noexcept
{
    if (timeBase.num() <= 0) {
        return std::nullopt;
    }
    // value = ticks * tb.den / (tb.num * TPS)
    const auto divisor = mulDiv(timeBase.num(), kTps, 1, Rounding::Floor);
    if (!divisor) {
        return std::nullopt;
    }
    return mulDiv(m_ticks, timeBase.den(), *divisor, rounding);
}

std::optional<Time> Time::checkedAdd(Time other) const noexcept
{
    std::int64_t r = 0;
#if defined(__GNUC__) || defined(__clang__)
    if (__builtin_add_overflow(m_ticks, other.m_ticks, &r)) {
        return std::nullopt;
    }
#else
    constexpr auto maxV = std::numeric_limits<std::int64_t>::max();
    constexpr auto minV = std::numeric_limits<std::int64_t>::min();
    if ((other.m_ticks > 0 && m_ticks > maxV - other.m_ticks) ||
        (other.m_ticks < 0 && m_ticks < minV - other.m_ticks)) {
        return std::nullopt;
    }
    r = m_ticks + other.m_ticks;
#endif
    return Time(r);
}

std::optional<Time> Time::checkedSub(Time other) const noexcept
{
    std::int64_t r = 0;
#if defined(__GNUC__) || defined(__clang__)
    if (__builtin_sub_overflow(m_ticks, other.m_ticks, &r)) {
        return std::nullopt;
    }
#else
    constexpr auto maxV = std::numeric_limits<std::int64_t>::max();
    constexpr auto minV = std::numeric_limits<std::int64_t>::min();
    if ((other.m_ticks < 0 && m_ticks > maxV + other.m_ticks) ||
        (other.m_ticks > 0 && m_ticks < minV + other.m_ticks)) {
        return std::nullopt;
    }
    r = m_ticks - other.m_ticks;
#endif
    return Time(r);
}

std::optional<Time> frameToTime(std::int64_t frame, const FrameRate& rate) noexcept
{
    // ticks = ceil(frame * TPS * den / num)
    const auto ticksPerNum = mulDiv(kTps, rate.den(), 1, Rounding::Floor);
    if (!ticksPerNum) {
        return std::nullopt;
    }
    const auto t = mulDiv(frame, *ticksPerNum, rate.num(), Rounding::Ceil);
    if (!t) {
        return std::nullopt;
    }
    return Time::fromTicks(*t);
}

std::optional<std::int64_t> timeToFrame(Time t, const FrameRate& rate) noexcept
{
    // frame = floor(ticks * num / (TPS * den))
    const auto divisor = mulDiv(kTps, rate.den(), 1, Rounding::Floor);
    if (!divisor) {
        return std::nullopt;
    }
    return mulDiv(t.ticks(), rate.num(), *divisor, Rounding::Floor);
}

std::optional<Time> snapToFrame(Time t, const FrameRate& rate) noexcept
{
    const auto f = timeToFrame(t, rate);
    if (!f) {
        return std::nullopt;
    }
    return frameToTime(*f, rate);
}

std::optional<Time> sampleToTime(std::int64_t sample, std::int64_t sampleRate) noexcept
{
    if (sampleRate <= 0) {
        return std::nullopt;
    }
    const auto t = mulDiv(sample, kTps, sampleRate, Rounding::Ceil);
    if (!t) {
        return std::nullopt;
    }
    return Time::fromTicks(*t);
}

std::optional<std::int64_t> timeToSample(Time t, std::int64_t sampleRate) noexcept
{
    if (sampleRate <= 0) {
        return std::nullopt;
    }
    return mulDiv(t.ticks(), sampleRate, kTps, Rounding::Floor);
}

} // namespace destiny
