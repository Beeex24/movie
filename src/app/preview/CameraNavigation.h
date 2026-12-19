#pragma once

// Camera operation on the preview (カメラ操作モード): turning mouse drags and
// wheel steps into camera settings. Pure computation, tested directly.
//
//   drag             turn: without a target the camera looks around
//                    (Y rotation right/left, X rotation up/down); with a
//                    target it orbits around the target
//   Shift + drag     move (pan) parallel to the screen; the target moves along
//   wheel            zoom (x1.1 per step)
//   Ctrl + wheel     move forward / back along the viewing direction (dolly)
//   reset            the default camera (target layers kept)

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

namespace destiny::ui {

/// Degrees per screen pixel when turning.
inline constexpr double kCameraTurnPerPixel = 0.25;

/// Turn by a drag of (dx, dy) screen pixels (right / down positive).
[[nodiscard]] model::CameraSettings turnCamera(const model::CameraSettings& start, double dx, double dy);

/// Move parallel to the screen by a drag of (dx, dy) canvas pixels: the
/// scene follows the mouse at the distance of the target (or of the
/// screen plane when there is none). `canvasScale`: canvas px per project px.
[[nodiscard]] model::CameraSettings panCamera(const model::CameraSettings& start, double dx, double dy,
                                              double canvasScale);

/// Zoom by wheel steps (positive: closer), within the allowed range.
[[nodiscard]] model::CameraSettings zoomCamera(const model::CameraSettings& start, double steps);

/// Move along the viewing direction by wheel steps (positive: forward), a
/// tenth of the distance to the target / screen plane per step; never past
/// the target.
[[nodiscard]] model::CameraSettings dollyCamera(const model::CameraSettings& start, double steps);

/// The default camera, keeping the target layer count.
[[nodiscard]] model::CameraSettings resetCamera(const model::CameraSettings& current);

} // namespace destiny::ui
