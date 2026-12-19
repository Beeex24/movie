#pragma once

#include "BuiltinEffects.h"

#include <array>

namespace destiny::render::builtin {

/// Moves the R, G and B channels by their own offsets (image pixels,
/// bilinear). The image grows evenly so nothing is cut and its centre stays.
/// Coverage is the largest of the channels'; channels not `present` are
/// removed (no colour, no coverage). Used by 色ずれ, RGBずれ, チャンネル分離.
void shiftChannels(EffectedImage& img, const std::array<std::array<double, 2>, 3>& offsets,
                   const std::array<bool, 3>& present);

} // namespace destiny::render::builtin
