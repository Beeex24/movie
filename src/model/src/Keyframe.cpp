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

bool motionAccelerates(MotionMode mode) noexcept
{
    switch (mode) {
    case MotionMode::Linear:
    case MotionMode::Curve:
    case MotionMode::IgnoreMiddle:
    case MotionMode::Repeat:
    case MotionMode::Interpolated:
    case MotionMode::Rotate: return true;
    case MotionMode::PerKey:
    case MotionMode::EaseInOut:
    case MotionMode::Jump:
    case MotionMode::Amount:
    case MotionMode::Random: return false;
    }
    return false;
}

bool validMotion(const Motion& m) noexcept
{
    return std::isfinite(m.amount) && std::abs(m.amount) <= kMaxMotionAmount && m.interval >= 1 &&
           m.interval <= kMaxMotionInterval;
}

double accelerate(double t, bool acc, bool dec) noexcept
{
    t = std::clamp(t, 0.0, 1.0);
    if (acc && dec) {
        return t * t * (3.0 - 2.0 * t); // smoothstep
    }
    if (acc) {
        return t * t;
    }
    if (dec) {
        return 1.0 - (1.0 - t) * (1.0 - t);
    }
    return t;
}

namespace {

/// Cubic Hermite with Catmull-Rom tangents (value per frame) from the
/// neighbouring keyframes of segment i -> i+1; at the ends, the slope of
/// the segment itself.
double catmullRom(const std::vector<Keyframe>& keys, std::size_t i, double t)
{
    const Keyframe& a = keys[i];
    const Keyframe& b = keys[i + 1];
    const double span = static_cast<double>(b.frame - a.frame);
    const double slope = (b.value - a.value) / span;
    const double ma = i > 0 ? (b.value - keys[i - 1].value) / static_cast<double>(b.frame - keys[i - 1].frame) : slope;
    const double mb = i + 2 < keys.size()
                          ? (keys[i + 2].value - a.value) / static_cast<double>(keys[i + 2].frame - a.frame)
                          : slope;
    const double t2 = t * t;
    const double t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * span * ma + (-2 * t3 + 3 * t2) * b.value +
           (t3 - t2) * span * mb;
}

/// Deterministic value in [0, 1) for (seed, segment, step) (splitmix64).
double random01(std::uint32_t seed, std::size_t segment, std::int64_t step)
{
    std::uint64_t x = (static_cast<std::uint64_t>(seed) << 32) ^ (static_cast<std::uint64_t>(segment) * 0x9E3779B1u) ^
                      (static_cast<std::uint64_t>(step) * 0xBF58476D1CE4E5B9ull);
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    return static_cast<double>(x >> 11) / 9007199254740992.0; // 2^53
}

} // namespace

double Animation::linearValueAt(double frame) const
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
    const auto it = std::upper_bound(keys.begin(), keys.end(), frame,
                                     [](double f, const Keyframe& k) { return f < static_cast<double>(k.frame); });
    const Keyframe& b = *it;
    const Keyframe& a = *(it - 1);
    const double t = (frame - static_cast<double>(a.frame)) / static_cast<double>(b.frame - a.frame);
    return a.value + (b.value - a.value) * t;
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
    const Motion& m = motion;
    if (m.mode == MotionMode::IgnoreMiddle) {
        const double t = (frame - static_cast<double>(keys.front().frame)) /
                         static_cast<double>(keys.back().frame - keys.front().frame);
        return keys.front().value + (keys.back().value - keys.front().value) * accelerate(t, m.accelerate, m.decelerate);
    }
    if (m.mode == MotionMode::Interpolated) {
        double v = 0.0;
        interpolatedPath({this}, frame, &v);
        return v;
    }
    // First key after `frame`.
    const auto it = std::upper_bound(keys.begin(), keys.end(), frame,
                                     [](double f, const Keyframe& k) { return f < static_cast<double>(k.frame); });
    const std::size_t i = static_cast<std::size_t>(it - keys.begin()) - 1; // segment i -> i+1
    const Keyframe& b = *it;
    const Keyframe& a = keys[i];
    const double span = static_cast<double>(b.frame - a.frame);
    const double local = frame - static_cast<double>(a.frame);
    const double t = local / span;
    const double shaped = accelerate(t, m.accelerate, m.decelerate);
    switch (m.mode) {
    case MotionMode::PerKey:
        if (a.interp == Interpolation::Bezier) {
            return a.value + (b.value - a.value) * bezierEase(a.bezier, t);
        }
        if (a.interp == Interpolation::Smooth) {
            return catmullRom(keys, i, t);
        }
        return a.value + (b.value - a.value) * ease(a.interp, t);
    case MotionMode::Linear: return a.value + (b.value - a.value) * shaped;
    case MotionMode::EaseInOut: return a.value + (b.value - a.value) * ease(Interpolation::EaseInOut, t);
    case MotionMode::Curve: return catmullRom(keys, i, shaped);
    case MotionMode::Jump: return a.value;
    case MotionMode::Amount: return a.value + m.amount * local;
    case MotionMode::Random: {
        // Steps of `interval` frames: step k (k = 0 .. n) starts at frame
        // k * interval of the segment; its value is random except step 0
        // (the start value) and the segment's end (the end value), so the
        // value never jumps at a keyframe.
        const double interval = static_cast<double>(std::max<std::int64_t>(1, m.interval));
        const auto steps = static_cast<std::int64_t>(std::ceil(span / interval)); // the end is step `steps`
        const auto k = std::min<std::int64_t>(static_cast<std::int64_t>(std::floor(local / interval)), steps - 1);
        auto stepValue = [&](std::int64_t j) { return j <= 0 ? 0.0 : j >= steps ? 1.0 : random01(m.seed, i, j); };
        double r = stepValue(k);
        if (m.smooth) {
            const double from = static_cast<double>(k) * interval;
            const double to = std::min(span, from + interval);
            const double u = std::clamp((local - from) / (to - from), 0.0, 1.0);
            r += (stepValue(k + 1) - r) * (u * u * (3.0 - 2.0 * u));
        }
        return a.value + (b.value - a.value) * r;
    }
    case MotionMode::Repeat: {
        const double phase = local / static_cast<double>(std::max<std::int64_t>(1, m.interval));
        const auto n = static_cast<std::int64_t>(std::floor(phase));
        const double u = accelerate(phase - static_cast<double>(n), m.accelerate, m.decelerate);
        const double w = n % 2 == 0 ? u : 1.0 - u;
        return a.value + (b.value - a.value) * w;
    }
    case MotionMode::Rotate: {
        const double d = std::remainder(b.value - a.value, 360.0);
        return a.value + d * shaped;
    }
    case MotionMode::IgnoreMiddle:
    case MotionMode::Interpolated: break; // handled above
    }
    return a.value;
}

void interpolatedPath(const std::vector<const Animation*>& animations, double frame, double* out)
{
    const std::size_t dims = animations.size();
    if (dims == 0) {
        return;
    }
    std::vector<std::int64_t> frames;
    for (const Animation* a : animations) {
        for (const Keyframe& k : a->keys) {
            frames.push_back(k.frame);
        }
    }
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    auto pointAt = [&](double f, double* p) {
        for (std::size_t d = 0; d < dims; ++d) {
            p[d] = animations[d]->linearValueAt(f);
        }
    };
    const double first = static_cast<double>(frames.front());
    const double last = static_cast<double>(frames.back());
    if (frames.size() < 2 || frame <= first) {
        pointAt(first, out);
        return;
    }
    if (frame >= last) {
        pointAt(last, out);
        return;
    }
    // The points, without repeats (a value standing still adds no path).
    std::vector<double> pts; // dims per point
    std::vector<double> p(dims);
    for (const std::int64_t f : frames) {
        pointAt(static_cast<double>(f), p.data());
        const std::size_t n = pts.size() / dims;
        if (n > 0 && std::equal(p.begin(), p.end(), pts.end() - static_cast<std::ptrdiff_t>(dims))) {
            continue;
        }
        pts.insert(pts.end(), p.begin(), p.end());
    }
    const std::size_t count = pts.size() / dims;
    if (count < 2) {
        std::copy_n(pts.begin(), dims, out);
        return;
    }
    auto at = [&](std::ptrdiff_t i, std::size_t d) -> double {
        // Ends: reflected neighbours, so the curve leaves / arrives straight.
        if (i < 0) {
            return 2.0 * pts[d] - pts[dims + d];
        }
        if (i >= static_cast<std::ptrdiff_t>(count)) {
            return 2.0 * pts[(count - 1) * dims + d] - pts[(count - 2) * dims + d];
        }
        return pts[static_cast<std::size_t>(i) * dims + d];
    };
    auto dist = [&](std::ptrdiff_t i, std::ptrdiff_t j) {
        double s = 0.0;
        for (std::size_t d = 0; d < dims; ++d) {
            const double v = at(j, d) - at(i, d);
            s += v * v;
        }
        return std::sqrt(s);
    };
    // Centripetal Catmull-Rom (no loops or cusps), Barry-Goldman form.
    auto evalSegment = [&](std::size_t seg, double u, double* q) {
        const auto i = static_cast<std::ptrdiff_t>(seg);
        const double t0 = 0.0;
        const double t1 = t0 + std::max(1e-9, std::sqrt(dist(i - 1, i)));
        const double t2 = t1 + std::max(1e-9, std::sqrt(dist(i, i + 1)));
        const double t3 = t2 + std::max(1e-9, std::sqrt(dist(i + 1, i + 2)));
        const double t = t1 + (t2 - t1) * u;
        for (std::size_t d = 0; d < dims; ++d) {
            const double p0 = at(i - 1, d), p1 = at(i, d), p2 = at(i + 1, d), p3 = at(i + 2, d);
            const double a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1;
            const double a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2;
            const double a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3;
            const double b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2;
            const double b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3;
            q[d] = (t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2;
        }
    };
    // Arc length table: kSteps samples per segment.
    constexpr int kSteps = 32;
    const std::size_t segments = count - 1;
    std::vector<double> cumulative(segments * kSteps + 1, 0.0);
    std::vector<double> prev(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(dims));
    std::vector<double> cur(dims);
    for (std::size_t s = 0; s < segments; ++s) {
        for (int k = 1; k <= kSteps; ++k) {
            evalSegment(s, static_cast<double>(k) / kSteps, cur.data());
            double len = 0.0;
            for (std::size_t d = 0; d < dims; ++d) {
                len += (cur[d] - prev[d]) * (cur[d] - prev[d]);
            }
            const std::size_t idx = s * kSteps + static_cast<std::size_t>(k);
            cumulative[idx] = cumulative[idx - 1] + std::sqrt(len);
            prev = cur;
        }
    }
    const Motion& m = animations.front()->motion;
    const double target = accelerate((frame - first) / (last - first), m.accelerate, m.decelerate) * cumulative.back();
    const auto it = std::lower_bound(cumulative.begin() + 1, cumulative.end(), target);
    const std::size_t idx = std::min<std::size_t>(static_cast<std::size_t>(it - cumulative.begin()), cumulative.size() - 1);
    const double lo = cumulative[idx - 1];
    const double hi = cumulative[idx];
    const double frac = hi > lo ? (target - lo) / (hi - lo) : 0.0;
    const std::size_t seg = (idx - 1) / kSteps;
    const double u = (static_cast<double>((idx - 1) % kSteps) + frac) / kSteps;
    evalSegment(seg, u, out);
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

const char* toString(MotionMode mode) noexcept
{
    switch (mode) {
    case MotionMode::PerKey: return "perKey";
    case MotionMode::Linear: return "linear";
    case MotionMode::EaseInOut: return "easeInOut";
    case MotionMode::Curve: return "curve";
    case MotionMode::Jump: return "jump";
    case MotionMode::IgnoreMiddle: return "ignoreMiddle";
    case MotionMode::Amount: return "amount";
    case MotionMode::Random: return "random";
    case MotionMode::Repeat: return "repeat";
    case MotionMode::Interpolated: return "interpolated";
    case MotionMode::Rotate: return "rotate";
    }
    return "perKey";
}

std::optional<MotionMode> motionModeFromString(std::string_view s) noexcept
{
    for (MotionMode m : {MotionMode::PerKey, MotionMode::Linear, MotionMode::EaseInOut, MotionMode::Curve,
                         MotionMode::Jump, MotionMode::IgnoreMiddle, MotionMode::Amount, MotionMode::Random,
                         MotionMode::Repeat, MotionMode::Interpolated, MotionMode::Rotate}) {
        if (s == toString(m)) {
            return m;
        }
    }
    return std::nullopt;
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
