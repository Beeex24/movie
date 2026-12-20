#pragma once

// シェイプ: draws shape objects (fill, stroke, パスのトリミング, リピーター)
// from the outline computed by the engine (render/ShapeGeometry.h).

#include "custom/CustomObjects.h"

namespace destiny::ui {

/// Registers the drawing of "destiny.shape". Safe to call more than once.
void registerShapeObject();

/// The shape object's picture (exposed for tests).
[[nodiscard]] RgbaImage drawShapeObject(const GeneratorInput& in);

} // namespace destiny::ui
