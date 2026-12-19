#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace destiny::model {

/// How the value moves from a keyframe to the next one.
enum class Interpolation {
    Linear,
    Hold,      ///< keeps the value until the next keyframe (jump)
    EaseIn,    ///< starts slowly (cubic)
    EaseOut,   ///< ends slowly (cubic)
    EaseInOut, ///< starts and ends slowly (cubic)
    /// A smooth curve through the keyframes (Catmull-Rom: the speed at a
    /// keyframe follows its neighbours, so motion does not stop or jerk at
    /// keyframes; it may overshoot slightly between very uneven keyframes).
    Smooth,
    /// Timing curve with two control points (Keyframe::bezier, like CSS
    /// cubic-bezier(x1, y1, x2, y2)).
    Bezier,
};

/// Progress 0..1 between two keyframes mapped through the curve (Smooth is
/// linear here: it needs the neighbouring keyframes, see Animation::valueAt;
/// Bezier uses the default control points: use bezierEase).
[[nodiscard]] double ease(Interpolation interp, double t) noexcept;

/// Control points (x1, y1, x2, y2) of a Bezier timing curve from (0, 0) to
/// (1, 1). x1 and x2 must be in [0, 1] (time only moves forward); y may
/// leave [0, 1] (overshoot), within [-2, 3].
using BezierHandles = std::array<double, 4>;
inline constexpr BezierHandles kDefaultBezier{0.25, 0.1, 0.25, 1.0}; ///< CSS "ease"
[[nodiscard]] double bezierEase(const BezierHandles& h, double t) noexcept;
[[nodiscard]] bool validBezier(const BezierHandles& h) noexcept;

struct Keyframe {
    std::int64_t frame = 0; ///< relative to the clip's first frame (moves with the clip)
    double value = 0.0;
    Interpolation interp = Interpolation::Linear; ///< curve towards the next keyframe
    BezierHandles bezier = kDefaultBezier;        ///< used when interp is Bezier

    friend bool operator==(const Keyframe&, const Keyframe&) = default;
};

/// A value that changes over time: keyframes sorted by frame, one per frame.
/// This one type serves every animatable value (object placement, volume,
/// effect parameters, and later anything a plugin declares).
///
/// Before the first keyframe the first value holds, after the last one the
/// last value holds. Keyframes may lie outside the clip (e.g. after the clip
/// was trimmed); they still shape the curve inside it, so trimming a clip and
/// trimming it back changes nothing.
struct Animation {
    std::vector<Keyframe> keys;

    [[nodiscard]] bool empty() const noexcept { return keys.empty(); }
    /// Value at a (possibly fractional) clip-relative frame. Requires !empty().
    [[nodiscard]] double valueAt(double frame) const;
    [[nodiscard]] const Keyframe* find(std::int64_t frame) const;
    /// Adds or replaces the keyframe at k.frame.
    void set(const Keyframe& k);
    /// Returns false when there is no keyframe at that frame.
    bool remove(std::int64_t frame);
    /// Moves every keyframe by delta frames.
    void shift(std::int64_t delta);
    /// Nearest keyframe strictly before / after `frame`.
    [[nodiscard]] std::optional<std::int64_t> previous(std::int64_t frame) const;
    [[nodiscard]] std::optional<std::int64_t> next(std::int64_t frame) const;

    friend bool operator==(const Animation&, const Animation&) = default;
};

[[nodiscard]] const char* toString(Interpolation interp) noexcept;
[[nodiscard]] std::optional<Interpolation> interpolationFromString(std::string_view s) noexcept;

} // namespace destiny::model
