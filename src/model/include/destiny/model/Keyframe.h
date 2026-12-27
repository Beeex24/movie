#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace destiny::model {

/// How the value moves from a keyframe to the next one.
/// New curves are added as enum values + a case in ease() (or, for curves that
/// look at the neighbouring keyframes like Curve, in Animation::valueAt()).
enum class Interpolation {
    Linear,
    Hold,      ///< keeps the value until the next keyframe (jump)
    EaseIn,    ///< starts slowly (cubic)
    EaseOut,   ///< ends slowly (cubic)
    EaseInOut, ///< starts and ends slowly (cubic)
    Curve,     ///< smooth curve through the neighbouring keyframes (Catmull-Rom, AviUtl "曲線移動")
};

/// Progress 0..1 between two keyframes mapped through the curve.
/// Curve depends on the neighbouring keyframes and is evaluated by
/// Animation::valueAt(); here it behaves like Linear.
[[nodiscard]] double ease(Interpolation interp, double t) noexcept;

/// Every interpolation, in the order shown to the user.
inline constexpr Interpolation kAllInterpolations[] = {
    Interpolation::Linear,  Interpolation::EaseIn, Interpolation::EaseOut,
    Interpolation::EaseInOut, Interpolation::Curve, Interpolation::Hold,
};

struct Keyframe {
    std::int64_t frame = 0; ///< relative to the clip's first frame (moves with the clip)
    double value = 0.0;
    Interpolation interp = Interpolation::Linear; ///< curve towards the next keyframe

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
