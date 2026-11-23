#pragma once

#include "destiny/model/TimelineEdit.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace destiny::model {

/// Animatable values are addressed by a path string, so one keyframe system
/// serves all of them (and later plugin-declared values):
///   "transform.x", "transform.y", "transform.scaleX", "transform.scaleY",
///   "transform.rotation", "transform.opacity", "volume",
///   "effect.<effect id>.<parameter key>"
/// Clip values are stored in Clip::animations, effect parameters in
/// Effect::animations (keyed by parameter key). The plain value
/// (Clip::transform etc.) is used only while a value has no keyframes.
namespace param {
inline constexpr const char* kX = "transform.x";
inline constexpr const char* kY = "transform.y";
inline constexpr const char* kScaleX = "transform.scaleX";
inline constexpr const char* kScaleY = "transform.scaleY";
inline constexpr const char* kRotation = "transform.rotation";
inline constexpr const char* kOpacity = "transform.opacity";
inline constexpr const char* kVolume = "volume";
[[nodiscard]] std::string effect(const EffectId& effect, std::string_view key);
} // namespace param

/// Valid range of an animatable value.
struct AnimatableInfo {
    std::string path;
    std::string label; ///< user-facing (Japanese)
    double min = 0.0;
    double max = 0.0;
    bool minExclusive = false; ///< scale must stay above 0
};

/// Paths that can be animated on this clip (placement for visual objects,
/// volume for audio, and every numeric parameter of its known effects).
[[nodiscard]] std::vector<AnimatableInfo> animatableValues(const Clip& clip);
[[nodiscard]] std::optional<AnimatableInfo> animatableInfo(const Clip& clip, std::string_view path);

/// nullptr when the value has no keyframes.
[[nodiscard]] const Animation* animationOf(const Clip& clip, std::string_view path);
/// Value at a clip-relative frame (keyframes if any, else the plain value).
[[nodiscard]] double valueAt(const Clip& clip, std::string_view path, double localFrame);

/// Evaluated placement / volume / effect at a clip-relative frame.
[[nodiscard]] Transform transformAt(const Clip& clip, double localFrame);
[[nodiscard]] double volumeAt(const Clip& clip, double localFrame);
[[nodiscard]] Effect effectAt(const Effect& effect, double localFrame);

/// Frames (clip-relative, sorted, unique) that hold a keyframe of any value.
[[nodiscard]] std::vector<std::int64_t> keyframeFrames(const Clip& clip);

/// Moves every keyframe of the clip and its effects (used when the clip's
/// start moves while its content stays: trimming the start, splitting).
void shiftKeyframes(Clip& clip, std::int64_t delta);

namespace edit {

/// Adds or replaces a keyframe. The value must be within the value's range.
EditResult setKeyframe(Timeline& tl, const ClipId& clip, const std::string& path, const Keyframe& key);
/// Removes a keyframe. When the last one goes, the value stays at that
/// keyframe's value (the object does not jump).
EditResult removeKeyframe(Timeline& tl, const ClipId& clip, const std::string& path, std::int64_t frame);
EditResult setKeyframeInterpolation(Timeline& tl, const ClipId& clip, const std::string& path, std::int64_t frame,
                                    Interpolation interp);
/// Removes all keyframes; the value becomes what it was at `atFrame`.
EditResult clearAnimation(Timeline& tl, const ClipId& clip, const std::string& path, std::int64_t atFrame);
/// Changes a value as seen at `localFrame`: with keyframes, adds or updates
/// the keyframe there (a new keyframe gets the curve of the segment it splits);
/// without, changes the plain value.
EditResult setValueAt(Timeline& tl, const ClipId& clip, const std::string& path, std::int64_t localFrame,
                      double value);
/// setValueAt for every placement value that differs from transformAt(localFrame).
EditResult applyTransformAt(Timeline& tl, const ClipId& clip, std::int64_t localFrame, const Transform& transform);

} // namespace edit

} // namespace destiny::model
