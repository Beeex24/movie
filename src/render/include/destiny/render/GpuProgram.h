#pragma once

// GPU versions of effects, described without any graphics API: a list of
// fragment-shader passes with their uniforms. The app runs them with
// OpenGL (src/app/gpu); the engine falls back to the CPU processor when a
// plan is missing, refused or fails, so this is purely an acceleration.

#include "destiny/model/Effect.h"
#include "destiny/render/Effects.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace destiny::render {

/// A small float table (e.g. tone curves), read in GLSL with
/// texelFetch(name, ivec2(i, 0), 0) as vec4.
struct GpuTable {
    std::string name;
    std::vector<float> rgba; ///< 4 floats per entry
};

/// One full-screen pass. The shader is the body of a GLSL 3.30 fragment
/// shader that defines `vec4 effect()`, returning the PREMULTIPLIED colour
/// (colour x alpha, 0..1) of the output pixel `outPixel()`. Available (the
/// "prelude" of the backend):
///
///   ivec2 outPixel();                   // output pixel, (0, 0) = top left
///   vec4  prevAt(ivec2 p);              // previous pass (pass 0: the input), 0 outside
///   vec4  prevClamped(ivec2 p);         // ... nearest edge pixel outside
///   vec4  inputAt(ivec2 p);             // the effect's input, 0 outside
///   vec4  inputBilinear(vec2 pos);      // bilinear, pixel centres at i + 0.5, 0 outside
///   vec4  prevBilinear(vec2 pos);
///   ivec2 prevSize(); ivec2 inputSize();
///
/// Textures are premultiplied RGBA float.
struct GpuPass {
    std::string shader;
    int width = 0;
    int height = 0;
    std::vector<std::pair<std::string, std::vector<float>>> floats; ///< float / vec2 / vec3 / vec4 (1..4) or mat3 (9, column-major)
    std::vector<std::pair<std::string, std::vector<int>>> ints;     ///< int / ivec2..4
    std::vector<GpuTable> tables;
};

struct GpuPlan {
    std::vector<GpuPass> passes;
    double offsetX = 0.0; ///< added to EffectedImage::offsetX/Y (like the CPU processor does)
    double offsetY = 0.0;
};

/// Builds the passes for an input of inWidth x inHeight, or nothing (the
/// CPU does it: e.g. values the GPU version does not cover).
using GpuPlanFn = std::optional<GpuPlan> (*)(int inWidth, int inHeight, const model::Effect& effect,
                                             const EffectContext& ctx);

/// The plan for `effect` (registered with its EffectDefinition), or nothing.
[[nodiscard]] std::optional<GpuPlan> gpuPlanFor(int inWidth, int inHeight, const model::Effect& effect,
                                                const EffectContext& ctx);
/// Effect types that have a GPU plan.
[[nodiscard]] std::vector<std::string> gpuCapableEffects();

/// Straight RGBA8 -> premultiplied float (0..1), and back with the same
/// rounding as the CPU kernels (alpha below half a step is transparent).
[[nodiscard]] std::vector<float> toPremultipliedFloat(const RgbaImage& img);
[[nodiscard]] RgbaImage fromPremultipliedFloat(const std::vector<float>& rgba, int width, int height);

} // namespace destiny::render
