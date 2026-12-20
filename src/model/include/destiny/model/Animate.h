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
///   "transform.z", "transform.rotationX", "transform.rotationY",
///   "transform.scaleZ", "transform.anchorX/Y/Z" (extended drawing),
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
// Extended (3D) drawing only.
inline constexpr const char* kZ = "transform.z";
inline constexpr const char* kRotationX = "transform.rotationX";
inline constexpr const char* kRotationY = "transform.rotationY";
inline constexpr const char* kScaleZ = "transform.scaleZ";
inline constexpr const char* kAnchorX = "transform.anchorX";
inline constexpr const char* kAnchorY = "transform.anchorY";
inline constexpr const char* kAnchorZ = "transform.anchorZ";
// Camera control objects.
inline constexpr const char* kCameraX = "camera.x";
inline constexpr const char* kCameraY = "camera.y";
inline constexpr const char* kCameraZ = "camera.z";
inline constexpr const char* kCameraRotationX = "camera.rotationX";
inline constexpr const char* kCameraRotationY = "camera.rotationY";
inline constexpr const char* kCameraRotationZ = "camera.rotationZ";
inline constexpr const char* kCameraZoom = "camera.zoom";
inline constexpr const char* kCameraFocalLength = "camera.focalLength"; ///< the angle of view is animated through it
inline constexpr const char* kCameraTargetX = "camera.targetX";
inline constexpr const char* kCameraTargetY = "camera.targetY";
inline constexpr const char* kCameraTargetZ = "camera.targetZ";
inline constexpr const char* kVolume = "volume";
inline constexpr const char* kPathProgress = "pathProgress"; ///< パスに沿って移動 (0..100 %)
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

/// True for the placement values that only extended (3D) drawing uses.
[[nodiscard]] bool isExtendedOnly(std::string_view path) noexcept;

/// Paths that can be animated on this clip (placement for visual objects
/// — the 3D values only while the clip uses extended drawing —,
/// volume for audio, and every numeric parameter of its known effects).
[[nodiscard]] std::vector<AnimatableInfo> animatableValues(const Clip& clip);
[[nodiscard]] std::optional<AnimatableInfo> animatableInfo(const Clip& clip, std::string_view path);

/// nullptr when the value has no keyframes.
[[nodiscard]] const Animation* animationOf(const Clip& clip, std::string_view path);
/// Value at a clip-relative frame (keyframes if any, else the plain value).
[[nodiscard]] double valueAt(const Clip& clip, std::string_view path, double localFrame);

/// Evaluated placement / volume / effect at a clip-relative frame.
[[nodiscard]] Transform transformAt(const Clip& clip, double localFrame);
/// Evaluated camera settings of a camera control object (keyframes of
/// "camera.*" over Clip::camera; "注視点を見る" and the target layer count
/// are not animated).
[[nodiscard]] CameraSettings cameraSettingsAt(const Clip& clip, double localFrame);
[[nodiscard]] double volumeAt(const Clip& clip, double localFrame);
[[nodiscard]] Effect effectAt(const Effect& effect, double localFrame);

/// The X, Y and Z paths of the position `path` belongs to (object position,
/// anchor, camera position, camera target), or empty. In Interpolated mode
/// those of them in that mode move together at constant speed in 3D.
[[nodiscard]] std::vector<std::string> spatialGroup(std::string_view path);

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
/// The same for camera settings (cameraSettingsAt); the values that cannot
/// be animated are set directly. The result must pass checkCamera.
EditResult applyCameraAt(Timeline& tl, const ClipId& clip, std::int64_t localFrame, const CameraSettings& camera);
/// Sets how a value moves through its keyframes (移動方法). A value that
/// does not move yet gets keyframes at the first and the last frame of the
/// object holding its current value. For a member
/// of a position (spatialGroup), the other axes that move get the same
/// motion, so the position follows one path. A value that starts moving
/// later takes the motion of the other axes of its position.
EditResult setMotion(Timeline& tl, const ClipId& clip, const std::string& path, const Motion& motion);
/// Sets the curve of a keyframe to Bezier with the given control points.
EditResult setKeyframeBezier(Timeline& tl, const ClipId& clip, const std::string& path, std::int64_t frame,
                             const BezierHandles& handles);

} // namespace edit

} // namespace destiny::model
