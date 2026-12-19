#pragma once

#include "destiny/render/Effects.h"
#include "destiny/render/GpuProgram.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace destiny::render {

/// Where a processor runs. Only CPU processors exist today; the GPU path
/// (effect phase 7) will add processors that declare Gpu and keep the CPU one
/// as the reference implementation and fallback.
enum class EffectBackend { Cpu, Gpu };

/// Processing half of a visual effect. Implementations must be stateless
/// (or internally synchronized): the preview and the export call the same
/// processor from different threads at the same time.
class VideoEffectProcessor {
public:
    virtual ~VideoEffectProcessor() = default;
    /// Processes `img` (may replace the image or move its centre). `effect`
    /// carries the values for this frame (keyframes already evaluated).
    virtual void process(EffectedImage& img, const model::Effect& effect, const EffectContext& ctx) const = 0;
    /// True when these values change nothing (lets the engine skip work).
    [[nodiscard]] virtual bool isIdentity(const model::Effect& /*effect*/) const { return false; }
    [[nodiscard]] virtual EffectBackend backend() const { return EffectBackend::Cpu; }
};

/// True when the values of `effect` change nothing (the engine skips it).
using EffectIdentityFn = bool (*)(const model::Effect& effect);

/// Optional accelerated implementation of some effects (e.g. OpenGL in the
/// app). The engine asks it first for every effect it supports and falls
/// back to the CPU processor when it declines or fails, so results never go
/// missing. Implementations must be thread-safe (the preview and the export
/// render on different threads) and must leave `img` untouched when they
/// return false.
class GpuEffectBackend {
public:
    virtual ~GpuEffectBackend() = default;
    [[nodiscard]] virtual bool supports(std::string_view type) const = 0;
    /// True when the effect was applied.
    virtual bool process(EffectedImage& img, const model::Effect& effect, const EffectContext& ctx) = 0;
};

/// Installs (or with nullptr removes) the accelerated backend.
void setGpuBackend(std::shared_ptr<GpuEffectBackend> backend);
[[nodiscard]] std::shared_ptr<GpuEffectBackend> gpuBackend();

/// Called when an effect fails (an exception from a processor). The effect
/// is skipped for that frame; the handler may be called from any thread.
using EffectErrorHandler = std::function<void(const std::string& effectType, const std::string& message)>;
void setEffectErrorHandler(EffectErrorHandler handler);
/// Reports through the installed handler (used by backends too).
void reportEffectError(const std::string& effectType, const std::string& message);

/// What a transition knows besides its values.
struct TransitionContext {
    double scale = 1.0;      ///< canvas pixels per project pixel (pixel parameters are in project pixels)
    std::uint64_t seed = 0;  ///< stable per clip (random patterns)
};

/// Processing half of a シーンチェンジ: mixes two canvas-sized pictures.
/// Both are PREMULTIPLIED (colour already multiplied by alpha) and the same
/// size; `progress` runs from 0 (only `from`) to 1 (only `to`).
/// Implementations write the result into `to`. Stateless, thread-safe.
class TransitionProcessor {
public:
    virtual ~TransitionProcessor() = default;
    virtual void blend(RgbaImage& to, const RgbaImage& from, double progress, const model::Effect& effect,
                       const TransitionContext& ctx) const = 0;
};

/// Adapts a plain function (most effects need nothing more), optionally
/// with an identity test.
[[nodiscard]] std::shared_ptr<const VideoEffectProcessor> makeProcessor(VideoEffectFn fn,
                                                                        EffectIdentityFn identity = nullptr);

/// Audio effects that scale the volume: which parameter holds the gain and
/// how it maps to a linear factor (factor = clamp(value, min, max) * scale).
struct AudioGainDefinition {
    std::string param;
    double scale = 1.0;
    double min = 0.0;
    double max = 1.0;
};

/// Everything one effect contributes: its descriptor and its processing.
/// Each effect's source file builds one of these (render/src/effects/), so
/// adding an effect means adding one file and one line in BuiltinEffects.cpp.
struct EffectDefinition {
    model::EffectInfo info;
    std::shared_ptr<const VideoEffectProcessor> video; ///< visual effects
    std::optional<AudioGainDefinition> audioGain;      ///< audio effects
    std::shared_ptr<const TransitionProcessor> transition; ///< target Transition (シーンチェンジ)
    /// Optional GPU version (see GpuProgram.h); must give the same result as
    /// `video` within a few 8-bit steps (tested).
    GpuPlanFn gpu = nullptr;
};

/// Registers the descriptor in model::effectRegistry() and the processing
/// here. Returns an error (and registers nothing) for invalid definitions,
/// duplicate ids, a visual effect without a processor, etc.
[[nodiscard]] std::string registerEffect(EffectDefinition definition);

/// nullptr for audio effects and unknown types.
[[nodiscard]] const VideoEffectProcessor* findVideoProcessor(std::string_view type);
[[nodiscard]] const AudioGainDefinition* findAudioGain(std::string_view type);
[[nodiscard]] const TransitionProcessor* findTransitionProcessor(std::string_view type);

/// Registers the built-in effects (once; safe to call any number of times
/// from any thread). Called by the application at start-up and by tests.
void registerBuiltinEffects();

} // namespace destiny::render
