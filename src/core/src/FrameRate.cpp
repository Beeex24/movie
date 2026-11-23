#include "destiny/core/FrameRate.h"

#include <cstdio>

namespace destiny {

namespace {
constexpr std::int64_t kMaxFps = 1000;
constexpr std::int64_t kMinFpsDen = 1000; // i.e. min 1/1000 fps
} // namespace

std::optional<FrameRate> FrameRate::fromRational(Rational r) noexcept
{
    if (r.num() <= 0) {
        return std::nullopt;
    }
    // r <= kMaxFps  &&  r >= 1/kMinFpsDen
    const auto maxRate = Rational::create(kMaxFps, 1);
    const auto minRate = Rational::create(1, kMinFpsDen);
    if (!maxRate || !minRate || r > *maxRate || r < *minRate) {
        return std::nullopt;
    }
    return FrameRate(r);
}

std::optional<FrameRate> FrameRate::create(std::int64_t num, std::int64_t den) noexcept
{
    const auto r = Rational::create(num, den);
    if (!r) {
        return std::nullopt;
    }
    return fromRational(*r);
}

std::int64_t FrameRate::nominalFps() const noexcept
{
    // Round to nearest integer; at least 1.
    const std::int64_t n = (num() + den() / 2) / den();
    return n < 1 ? 1 : n;
}

std::string FrameRate::displayName() const
{
    char buf[32];
    if (den() == 1) {
        std::snprintf(buf, sizeof buf, "%lld fps", static_cast<long long>(num()));
    } else {
        std::snprintf(buf, sizeof buf, "%.2f fps", m_rate.toDouble());
    }
    return buf;
}

// The presets below are known-valid constants.
FrameRate FrameRate::fps23_976() noexcept { return FrameRate(*Rational::create(24000, 1001)); }
FrameRate FrameRate::fps24() noexcept { return FrameRate(*Rational::create(24, 1)); }
FrameRate FrameRate::fps25() noexcept { return FrameRate(*Rational::create(25, 1)); }
FrameRate FrameRate::fps29_97() noexcept { return FrameRate(*Rational::create(30000, 1001)); }
FrameRate FrameRate::fps30() noexcept { return FrameRate(*Rational::create(30, 1)); }
FrameRate FrameRate::fps50() noexcept { return FrameRate(*Rational::create(50, 1)); }
FrameRate FrameRate::fps59_94() noexcept { return FrameRate(*Rational::create(60000, 1001)); }
FrameRate FrameRate::fps60() noexcept { return FrameRate(*Rational::create(60, 1)); }

} // namespace destiny
