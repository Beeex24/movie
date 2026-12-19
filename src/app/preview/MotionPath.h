#pragma once

// The path an object moves along (移動経路) on the preview: where its
// position (X, Y, Z) is at every frame of the object, seen by the camera
// at the playhead, with its keyframes as points that can be dragged.
// Pure computation (no widgets), so it is tested directly.

#include "FrameRenderer.h"

#ifndef Q_MOC_RUN
#include "destiny/model/Animate.h"
#endif

#include <QPointF>
#include <QPolygonF>

#include <optional>
#include <vector>

namespace destiny::ui {

struct MotionPathKey {
    std::int64_t frame = 0; ///< clip-relative
    QPointF canvas;         ///< canvas pixels
};

struct MotionPath {
    std::vector<QPolygonF> lines; ///< canvas pixels; broken where the path is behind the camera
    std::vector<QPointF> dots;    ///< one per frame (spacing shows the speed)
    std::vector<MotionPathKey> keys;
};

/// Most frames sampled for the line (longer objects are sampled sparser).
inline constexpr int kMaxMotionPathSamples = 2000;

/// Canvas position of the position `p` (project pixels) of the object drawn
/// as `box` while it is at `now`: for extended objects through the camera
/// that drew it, else on the canvas plane. nullopt behind the camera.
[[nodiscard]] std::optional<QPointF> motionPathPoint(const LayerBox& box, const model::Transform& now,
                                                     const std::array<double, 3>& p, double canvasScale);

/// The path of `clip` drawn as `box` at clip frame `localFrame`; nullopt
/// when its position does not move (X, Y, Z have no keyframes).
[[nodiscard]] std::optional<MotionPath> buildMotionPath(const model::Clip& clip, const LayerBox& box,
                                                        double localFrame, double canvasScale);

/// The position a keyframe of the path stands for at clip frame `frame`:
/// the keyed values (between keyframes of other axes, straight between
/// theirs). In 補間移動 the object passes these points at other times, in
/// 中間点無視 not at all.
[[nodiscard]] std::array<double, 3> keyedPosition(const model::Clip& clip, std::int64_t frame);

/// Placement after dragging the path's keyframe at `frame` by `canvasDelta`
/// (canvas pixels) from `start` (keyedPosition there in x, y, z): moved along
/// the screen; only X / Y / Z that move (have keyframes) change, so the
/// rest of the path stays. nullopt when the point cannot be moved there.
[[nodiscard]] std::optional<model::Transform> dragMotionPathKey(const model::Clip& clip, const LayerBox& box,
                                                                const model::Transform& now,
                                                                const model::Transform& start,
                                                                const QPointF& canvasDelta, double canvasScale);

} // namespace destiny::ui
