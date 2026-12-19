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

/// How a whole animated value moves through its keyframes (AviUtl's
/// 移動方法). PerKey uses each keyframe's own curve (Keyframe::interp); every
/// other mode applies to all segments of the value and ignores those curves.
/// See docs/MOTION.md.
enum class MotionMode {
    PerKey,       ///< キーフレームごとの補間 (the curve of each keyframe)
    Linear,       ///< 直線移動
    EaseInOut,    ///< 加減速移動
    Curve,        ///< 曲線移動: a smooth curve through the keyframes (Catmull-Rom)
    Jump,         ///< 瞬間移動: holds each value until the next keyframe
    IgnoreMiddle, ///< 中間点無視: straight from the first to the last keyframe
    Amount,       ///< 移動量指定: from each keyframe on at Motion::amount per frame
    Random,       ///< ランダム移動: a new random value between the two keyframes every Motion::interval frames
    Repeat,       ///< 反復移動: back and forth between the two keyframes, one way per Motion::interval frames
    /// 補間移動: a curve through all keyframes at constant speed from the
    /// first to the last one (the middle keyframes give the shape, not the
    /// timing). X, Y and Z of a position in this mode move together at
    /// constant speed along the 3D path (see Animate.h).
    Interpolated,
    Rotate,       ///< 回転: angles turn the shorter way round (350° -> 10° is +20°)
};

/// Settings of MotionMode for one animated value.
struct Motion {
    MotionMode mode = MotionMode::PerKey;
    bool accelerate = false; ///< 加速: starts slowly (modes where motionAccelerates)
    bool decelerate = false; ///< 減速: ends slowly
    double amount = 1.0;     ///< Amount: change per frame (may be negative)
    std::int64_t interval = 10; ///< Random / Repeat: frames per step / per one way (>= 1)
    std::uint32_t seed = 0;     ///< Random: different seeds, different values
    bool smooth = false;        ///< Random: glide between the random values instead of jumping

    friend bool operator==(const Motion&, const Motion&) = default;
};

inline constexpr std::int64_t kMaxMotionInterval = 100000;
inline constexpr double kMaxMotionAmount = 1e6;

/// Modes where 加速 / 減速 apply.
[[nodiscard]] bool motionAccelerates(MotionMode mode) noexcept;
/// Valid settings (finite amount within ±kMaxMotionAmount, interval 1..kMaxMotionInterval).
[[nodiscard]] bool validMotion(const Motion& m) noexcept;
/// Progress 0..1 reshaped by 加速 / 減速 (identity when neither is set).
[[nodiscard]] double accelerate(double t, bool accelerate, bool decelerate) noexcept;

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
    Motion motion; ///< how the value moves through the keys


    [[nodiscard]] bool empty() const noexcept { return keys.empty(); }
    /// Value at a (possibly fractional) clip-relative frame. Requires !empty().
    /// Interpolated mode moves at constant speed along this value alone; for
    /// X/Y/Z moving together use model::valueAt / transformAt (Animate.h).
    [[nodiscard]] double valueAt(double frame) const;
    /// Straight-line value between the neighbouring keyframes (whatever the
    /// curves and mode): the points of an Interpolated path.
    [[nodiscard]] double linearValueAt(double frame) const;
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
[[nodiscard]] const char* toString(MotionMode mode) noexcept;
[[nodiscard]] std::optional<MotionMode> motionModeFromString(std::string_view s) noexcept;

/// Points of several values moving together in Interpolated mode (X, Y, Z
/// of a position): at every frame that holds a keyframe of any of them, each
/// value's linearValueAt. Writes one value per animation into `out` at
/// `frame`: the point at constant speed along a smooth curve through the
/// points, from the first to the last frame, with the 加速 / 減速 of
/// animations[0]. Every animation must be non-empty.
void interpolatedPath(const std::vector<const Animation*>& animations, double frame, double* out);

} // namespace destiny::model
