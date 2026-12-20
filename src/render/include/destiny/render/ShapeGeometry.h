#pragma once

// シェイプ (shape objects): their parameters and outlines. The outline is
// computed here, without Qt, because the engine also needs it for
// パスに沿って移動 (other objects following a shape's path). The app draws
// the outlines (fill, stroke, trimming, repeater). docs/SHAPES.md.

#include "destiny/model/Effect.h"

#include <array>
#include <vector>

namespace destiny::render {

/// A polyline in object pixels (the object's position is the origin; +y down).
struct ShapePath {
    std::vector<std::array<double, 2>> points;
    bool closed = false;
};

/// The shape generator's descriptor (target Generator, type "destiny.shape").
[[nodiscard]] model::EffectInfo shapeObjectInfo();

/// Outline of the shape with these values (before trimming and repeating),
/// finely sampled. Starts at the top and runs clockwise for closed shapes.
[[nodiscard]] ShapePath shapeOutline(const model::Effect& values);

/// パスのトリミング: the part from `startPercent` to `endPercent` of the
/// length, shifted by `offsetDegrees` (360° = once around). Closed paths
/// wrap around; the full range keeps the path closed. Empty when nothing
/// is left.
[[nodiscard]] std::vector<ShapePath> trimShape(const ShapePath& path, double startPercent, double endPercent,
                                               double offsetDegrees);

[[nodiscard]] double pathLength(const ShapePath& path);

struct PathPoint {
    double x = 0;
    double y = 0;
    double angle = 0; ///< direction of travel, degrees clockwise from +x
};
/// The point at `fraction` (0..1) of the length (wraps on closed paths).
[[nodiscard]] PathPoint pointAlong(const ShapePath& path, double fraction);

/// リピーター: the affine map of copy `index` (0 = the original):
/// x' = a x + c y + e, y' = b x + d y + f, as {a, b, c, d, e, f}.
[[nodiscard]] std::array<double, 6> repeaterMatrix(const model::Effect& values, int index);
/// Opacity (0..1) of copy `index` of `copies`.
[[nodiscard]] double repeaterOpacity(const model::Effect& values, int index, int copies);

} // namespace destiny::render
