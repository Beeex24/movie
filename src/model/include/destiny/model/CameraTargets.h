#pragma once

#include "destiny/model/Project.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Which camera control object films which objects (docs/CAMERA.md,
// "対象レイヤーの規則"). Pure functions of the timeline: the renderer, the
// properties panel and the tests all ask here, so the rules live in one place.
//
// Layers are the video tracks counted from the top, starting at 1 (audio
// tracks are not counted; hidden video tracks are, so numbers do not change
// when a track is hidden).

namespace destiny::model {

/// The camera in charge at one frame.
struct CameraAssignment {
    std::optional<ClipId> camera; ///< none: every object uses the default camera
    std::size_t cameraTrack = 0;  ///< index into Timeline::tracks
    int cameraLayer = 0;          ///< layer number of the camera
    int firstLayer = 0;           ///< target layers, inclusive (empty when last < first)
    int lastLayer = -1;
    /// Other enabled cameras on visible tracks at this frame: unused, since
    /// only one camera is in charge (the one on the upper track).
    std::vector<ClipId> ignoredCameras;
};

/// Layer number of every track (0 for audio tracks).
[[nodiscard]] std::vector<int> layerNumbers(const Timeline& tl);

/// The camera at `frame`: the enabled camera object on the topmost visible
/// video track. It films the `targetLayers` layers below its own (0 = all
/// layers below).
[[nodiscard]] CameraAssignment cameraAt(const Timeline& tl, std::int64_t frame);

/// Why an object is or is not filmed by the camera in charge.
enum class CameraTarget {
    Filmed,        ///< extended, in the target layers, not excluded
    NoCamera,      ///< no camera at this frame
    NotVisual,     ///< audio or a camera object
    Standard,      ///< standard drawing: never filmed
    Excluded,      ///< extended but set to "カメラの対象外"
    AboveCamera,   ///< on the camera's layer or above it
    OutsideRange,  ///< below the camera, past its target layers
};

/// The state of `clip` on track `trackIndex` under `assignment` (the
/// clip's own time is not checked: ask with the assignment of a frame
/// inside the clip).
[[nodiscard]] CameraTarget cameraTargetOf(const Timeline& tl, const CameraAssignment& assignment,
                                          std::size_t trackIndex, const Clip& clip);

/// The objects active at `frame` that the camera in charge films, top to bottom.
[[nodiscard]] std::vector<ClipId> filmedClips(const Timeline& tl, std::int64_t frame);

} // namespace destiny::model
