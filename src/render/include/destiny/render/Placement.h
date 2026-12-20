#pragma once

// Where an object is at a frame, with Phase 3 of the additional roadmap:
// エクスプレッション (values computed by expressions), 親子関係 (placed in
// its parent's coordinates) and パスに沿って移動 (on a shape's outline).
// Used by the frame plan and by the preview tools, so both agree.

#include "destiny/model/Project.h"

#include <cstdint>
#include <string>

namespace destiny::render {

/// The object's own placement at a local frame: keyframes, then expressions.
[[nodiscard]] model::Transform localTransformAt(const model::Clip& clip, double localFrame, double fps);
/// Camera values with expressions.
[[nodiscard]] model::CameraSettings localCameraAt(const model::Clip& clip, double localFrame, double fps);

/// The placement on screen (project pixels from the frame centre) at a
/// timeline frame: the local placement composed with the parent's
/// (position turned and scaled by the parent, rotations added, scales
/// multiplied; opacity is not inherited), or moved onto the followed path
/// (then the parent is not used). Parents outside their time hold their
/// first / last frame. Loops and chains deeper than 32 stop there.
[[nodiscard]] model::Transform worldTransformAt(const model::Timeline& timeline, const model::Clip& clip,
                                                std::int64_t frame, double fps);

/// The parent's world placement (identity when there is none): what turns
/// and scales a change of the object's own X / Y on screen.
[[nodiscard]] model::Transform parentTransformAt(const model::Timeline& timeline, const model::Clip& clip,
                                                 std::int64_t frame, double fps);

/// An effect (or generator) with its values at this frame already from
/// keyframes, with its expressions applied (clamped to the parameter ranges).
[[nodiscard]] model::Effect expressedEffect(const model::Clip& clip, const model::Effect& evaluated,
                                            double localFrame, double fps);

/// One value through its expression (when it has one). `error` gets the
/// expression's error (empty when fine).
[[nodiscard]] double expressedValue(const model::Clip& clip, const std::string& path, double base, double localFrame,
                                    double fps, std::string* error = nullptr);

} // namespace destiny::render
