#pragma once

// Helpers shared by the warp and noise effects (render-internal):
// a triangle-mesh image warp and 3D gradient noise.

#include "BuiltinEffects.h"

#include <cstdint>
#include <functional>

namespace destiny::render::builtin {

struct Vec2 {
    double x = 0;
    double y = 0;
};

/// Warps the image by a forward map: `forward(u, v)` gives where the source
/// point (u * width, v * height) lands, in source pixels (u, v in 0..1; it
/// is also called slightly outside, for smooth edges). The map is sampled
/// on a cells x cells grid and drawn as textured triangles (bilinear); where
/// the result folds over itself the later cell wins. The image grows to hold
/// the result, keeping the object's anchor (img.offsetX / offsetY moves by
/// the shift of the centre). Nothing happens if the result would be too large.
void meshWarp(EffectedImage& img, int cells, const std::function<Vec2(double u, double v)>& forward);

/// Improved Perlin gradient noise in about -1..1.
[[nodiscard]] double gradientNoise3(double x, double y, double z, std::uint64_t seed) noexcept;
/// Value noise (a random value per lattice point) in -1..1: `interpolate`
/// false gives blocks, true straight lines between the lattice values. Time
/// (z) always blends smoothly.
[[nodiscard]] double valueNoise3(double x, double y, double z, std::uint64_t seed, bool interpolate) noexcept;

/// Fractional Brownian motion: octaves of gradient noise. `octaves` may be
/// fractional (the last octave is weighted by the fraction). Each octave is
/// `lacunarity` times finer and `gain` times weaker. Normalised to about -1..1.
[[nodiscard]] double fbm3(double x, double y, double z, double octaves, double lacunarity, double gain,
                          std::uint64_t seed) noexcept;

} // namespace destiny::render::builtin
