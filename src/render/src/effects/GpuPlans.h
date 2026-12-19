#pragma once

// GPU plans of the built-in effects (see destiny/render/GpuProgram.h). Each
// mirrors its CPU processor step by step so both give the same pixels
// within a few 8-bit steps (checked by the tests and the backend's self-test).

#include "BuiltinEffects.h"

#include "destiny/render/GpuProgram.h"

#include <array>

namespace destiny::render::builtin {

std::optional<GpuPlan> gpuColorCorrection(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuColorTone(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuGaussianBlur(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuSharpen(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuRadialBlur(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuRaster(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuMosaic(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuColorShift(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuRgbShift(int w, int h, const model::Effect& e, const EffectContext& ctx);
std::optional<GpuPlan> gpuChannelSplit(int w, int h, const model::Effect& e, const EffectContext& ctx);

// ---- building blocks shared by the plans ----

/// Colour adjustment of the input (tables from prepareColorAdjust).
GpuPass colorAdjustPass(int w, int h, const ColorAdjust& adjust);
/// Copies the input into a canvas grown by padX/padY (transparent).
GpuPass padPass(int w, int h, int padX, int padY);
/// One box pass of radius r along x (horizontal) or y over the previous pass.
GpuPass boxPass(int w, int h, int r, bool horizontal, bool clampEdges);
/// Mixes the previous pass back towards the input (same size): "元画像との混合".
GpuPass mixPass(int w, int h, double amount);
/// Channel shift (色ずれ and relatives): offsets in image pixels.
std::optional<GpuPlan> channelShiftPlan(int w, int h, const std::array<std::array<double, 2>, 3>& off,
                                        const std::array<bool, 3>& present);

} // namespace destiny::render::builtin
