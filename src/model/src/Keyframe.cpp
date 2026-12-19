#include "destiny/model/Keyframe.h"

#include <algorithm>
#include <cmath>

namespace destiny::model {

double ease(Interpolation interp, double t) noexcept
{
    t = std::clamp(t, 0.0, 1.0);
    switch (interp) {
    case Interpolation::Linear: return t;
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
    case Interpolation::Smooth: return t;
    case Interpolation::Bezier: return bezierEase(kDefaultBezier, t);
    }
    return t;
}

bool validBezier(const BezierHandles& h) noexcept
{
    for (double v : h) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    return h[0] >= 0.0 && h[0] <= 1.0 && h[2] >= 0.0 && h[2] <= 1.0 && h[1] >= -2.0 && h[1] <= 3.0 &&
           h[3] >= -2.0 && h[3] <= 3.0;
}

double bezierEase(const BezierHandles& h, double t) noexcept
{
    if (!(t > 0.0)) {
        return 0.0;
    }
    if (t >= 1.0) {
        return 1.0;
    }
    // Cubic Bezier through (0,0), (x1,y1), (x2,y2), (1,1): find the curve
    // parameter s whose x is t (x is monotonic because x1, x2 are in [0, 1]),
    // then return y(s).
    auto coord = [](double a, double b, double s) {
        const double u = 1.0 - s;
        return 3.0 * u * u * s * a + 3.0 * u * s * s * b + s * s * s;
    };
    double lo = 0.0, hi = 1.0, s = t;
    for (int i = 0; i < 60; ++i) { // bisection: robust for any valid handles
        s = (lo + hi) / 2.0;
        if (coord(h[0], h[2], s) < t) {
            lo = s;
        } else {
            hi = s;
        }
    }
    return coord(h[1], h[3], (lo + hi) / 2.0);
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
    if (a.interp == Interpolation::Bezier) {
        return a.value + (b.value - a.value) * bezierEase(a.bezier, t);
    }
    if (a.interp == Interpolation::Smooth) {
        // Cubic Hermite with Catmull-Rom tangents (value per frame) from the
        // neighbouring keyframes; at the ends, the slope of this segment.
        const double slope = (b.value - a.value) / span;
        const bool hasPrev = it - 1 != keys.begin();
        const bool hasNext = it + 1 != keys.end();
        const double ma = hasPrev ? (b.value - (it - 2)->value) / static_cast<double>(b.frame - (it - 2)->frame) : slope;
        const double mb = hasNext ? ((it + 1)->value - a.value) / static_cast<double>((it + 1)->frame - a.frame) : slope;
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
    case Interpolation::Smooth: return "smooth";
    case Interpolation::Bezier: return "bezier";
    }
    return "linear";
}

std::optional<Interpolation> interpolationFromString(std::string_view s) noexcept
{
    for (Interpolation i : {Interpolation::Linear, Interpolation::Hold, Interpolation::EaseIn, Interpolation::EaseOut,
                            Interpolation::EaseInOut, Interpolation::Smooth, Interpolation::Bezier}) {
        if (s == toString(i)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace destiny::model
