#pragma once

// Helpers shared by the light effects (render-internal).

#include "BuiltinEffects.h"

namespace destiny::render::builtin {

/// Adds `light` (same size, straight alpha) onto `base` like light: colours
/// add up (premultiplied), coverage grows where the light falls outside the
/// object. `amount` scales the light (0..n).
void addLight(RgbaImage& base, const RgbaImage& light, double amount);

/// Light from the pixels brighter than `threshold` (0..255): each pixel keeps
/// its colour times `tint` (or becomes `tint` when `solid`), with an alpha
/// that rises from 0 at the threshold to the pixel's alpha at full white.
[[nodiscard]] RgbaImage brightPart(const RgbaImage& img, double threshold, std::uint32_t tintRgba, bool solid);

} // namespace destiny::render::builtin
