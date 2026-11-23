#pragma once

#include "destiny/core/Image.h"
#include "destiny/model/Project.h"

#include <string>

namespace destiny::ui {

/// Qt-based drawing of layers that are not decoded from media. Safe to call
/// from the renderer thread (paints into a QImage only).

/// Renders text with its style as vectors at the given scale (object scale x
/// preview scale), so it stays sharp at any size. The returned image is
/// centred on the text block: its centre is the object's position, whatever
/// the outline, shadow or background add on one side.
[[nodiscard]] RgbaImage rasterizeText(const std::string& utf8Text, const model::TextStyle& style, double scaleX,
                                      double scaleY);

/// Grey card with a warning, for media that is missing or not analysed yet.
[[nodiscard]] RgbaImage rasterizePlaceholder(const std::string& utf8Name, bool analyzing, int width, int height);

/// In-place box blur of an image's alpha (3 passes ~ Gaussian). Exposed for tests.
void blurAlpha(RgbaImage& image, int radius);

} // namespace destiny::ui
