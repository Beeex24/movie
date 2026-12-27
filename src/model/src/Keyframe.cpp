#include "destiny/model/Keyframe.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace destiny::model {

double ease(Interpolation interp, double t) noexcept
{
    t = std::clamp(t, 0.0, 1.0);
    switch (interp) {
    case Interpolation::Linear:
    case Interpolation::Curve: return t;
    case Interpolation::Hold: return 0.0;
    case Interpolation::EaseIn: return t * t * t;
    case Interpolation::EaseOut: {
        const double u = 1.0 - t;
        return 1.0 - u * u * u;
    }
    case Interpolation::EaseInOut:
        if (t < 0.5) {
            return 4.0 * t * t * t;
        } else {
            const double u = -2.0 * t + 2.0;
            return 1.0 - u * u * u / 2.0;
        }
    }
    return t;
}

double Animation::valueAt(double frame) const
{
    if (keys.empty()) {
        return 0.0;
    }
    if (frame <= static_cast<double>(keys.front().frame)) {
        return keys.front().value;
    }
    if (frame >= static_cast<double>(keys.back().frame)) {
        return keys.back().value;
    }
    // First key after `frame`.
    const auto it = std::upper_bound(keys.begin(), keys.end(), frame,
                                     [](double f, const Keyframe& k) { return f < static_cast<double>(k.frame); });
    const Keyframe& b = *it;
    const Keyframe& a = *(it - 1);
    const double span = static_cast<double>(b.frame - a.frame);
    const double t = (frame - static_cast<double>(a.frame)) / span;
    if (a.interp == Interpolation::Curve) {
        // Cubic Hermite with Catmull-Rom tangents (finite differences over
        // time, so uneven key spacing gives no overshoot spikes). Without a
        // neighbour the tangent points straight at the next/previous key.
        const auto ia = static_cast<std::size_t>(std::distance(keys.begin(), it - 1));
        const Keyframe* before = ia > 0 ? &keys[ia - 1] : nullptr;
        const Keyframe* after = ia + 2 < keys.size() ? &keys[ia + 2] : nullptr;
        const double slopeAB = (b.value - a.value) / span;
        const double ma = before ? (b.value - before->value) / static_cast<double>(b.frame - before->frame) : slopeAB;
        const double mb = after ? (after->value - a.value) / static_cast<double>(after->frame - a.frame) : slopeAB;
        const double t2 = t * t;
        const double t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * span * ma + (-2 * t3 + 3 * t2) * b.value +
               (t3 - t2) * span * mb;
    }
    return a.value + (b.value - a.value) * ease(a.interp, t);
}

const Keyframe* Animation::find(std::int64_t frame) const
{
    const auto it = std::lower_bound(keys.begin(), keys.end(), frame,
                                     [](const Keyframe& k, std::int64_t f) { return k.frame < f; });
    return it != keys.end() && it->frame == frame ? &*it : nullptr;
}

void Animation::set(const Keyframe& k)
{
    const auto it = std::lower_bound(keys.begin(), keys.end(), k.frame,
                                     [](const Keyframe& x, std::int64_t f) { return x.frame < f; });
    if (it != keys.end() && it->frame == k.frame) {
        *it = k;
    } else {
        keys.insert(it, k);
    }
}

bool Animation::remove(std::int64_t frame)
{
    const auto it = std::find_if(keys.begin(), keys.end(), [&](const Keyframe& k) { return k.frame == frame; });
    if (it == keys.end()) {
        return false;
    }
    keys.erase(it);
    return true;
}

void Animation::shift(std::int64_t delta)
{
    for (auto& k : keys) {
        k.frame += delta;
    }
}

std::optional<std::int64_t> Animation::previous(std::int64_t frame) const
{
    std::optional<std::int64_t> best;
    for (const auto& k : keys) {
        if (k.frame < frame) {
            best = k.frame;
        }
    }
    return best;
}

std::optional<std::int64_t> Animation::next(std::int64_t frame) const
{
    for (const auto& k : keys) {
        if (k.frame > frame) {
            return k.frame;
        }
    }
    return std::nullopt;
}

const char* toString(Interpolation interp) noexcept
{
    switch (interp) {
    case Interpolation::Linear: return "linear";
    case Interpolation::Hold: return "hold";
    case Interpolation::EaseIn: return "easeIn";
    case Interpolation::EaseOut: return "easeOut";
    case Interpolation::EaseInOut: return "easeInOut";
    case Interpolation::Curve: return "curve";
    }
    return "linear";
}

std::optional<Interpolation> interpolationFromString(std::string_view s) noexcept
{
    for (Interpolation i : kAllInterpolations) {
        if (s == toString(i)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace destiny::model
