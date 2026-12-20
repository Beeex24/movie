// Effect registry (processing side) and the single entry point that applies
// an effect chain to an image. No effect-specific code lives here.

#include <exception>
#include "destiny/render/EffectDefinition.h"

#include "destiny/model/EffectRegistry.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <shared_mutex>

namespace destiny::render {

namespace {

class FunctionProcessor final : public VideoEffectProcessor {
public:
    FunctionProcessor(VideoEffectFn fn, EffectIdentityFn identity) : m_fn(fn), m_identity(identity) {}
    void process(EffectedImage& img, const model::Effect& effect, const EffectContext& ctx) const override
    {
        m_fn(img, effect, ctx);
    }
    [[nodiscard]] bool isIdentity(const model::Effect& effect) const override
    {
        return m_identity && m_identity(effect);
    }

private:
    VideoEffectFn m_fn;
    EffectIdentityFn m_identity;
};

struct Processors {
    std::shared_mutex mutex;
    std::map<std::string, std::shared_ptr<const VideoEffectProcessor>, std::less<>> video;
    std::map<std::string, AudioGainDefinition, std::less<>> audio;
    std::map<std::string, std::shared_ptr<const TransitionProcessor>, std::less<>> transitions;
    std::map<std::string, GpuPlanFn, std::less<>> gpu;
};

Processors& processors()
{
    static Processors p;
    return p;
}

} // namespace

std::shared_ptr<const VideoEffectProcessor> makeProcessor(VideoEffectFn fn, EffectIdentityFn identity)
{
    return fn ? std::make_shared<FunctionProcessor>(fn, identity) : nullptr;
}

std::string registerEffect(EffectDefinition def)
{
    const bool audio = def.info.target == model::EffectTarget::Audio;
    const bool transition = def.info.target == model::EffectTarget::Transition;
    if (audio && !def.audioGain) {
        return def.info.type + "：音声エフェクトの処理がありません";
    }
    if (transition && !def.transition) {
        return def.info.type + "：シーンチェンジの処理がありません";
    }
    if (!audio && !transition && !def.video) {
        return def.info.type + "：映像エフェクトの処理がありません";
    }
    if (def.audioGain && !def.info.param(def.audioGain->param)) {
        return def.info.type + "：音量のパラメータ「" + def.audioGain->param + "」がありません";
    }
    const std::string type = def.info.type;
    if (std::string err = model::effectRegistry().add(std::move(def.info)); !err.empty()) {
        return err;
    }
    auto& p = processors();
    const std::unique_lock lock(p.mutex);
    if (audio) {
        p.audio.emplace(type, *def.audioGain);
    } else if (transition) {
        p.transitions.emplace(type, std::move(def.transition));
    } else {
        p.video.emplace(type, std::move(def.video));
        if (def.gpu) {
            p.gpu.emplace(type, def.gpu);
        }
    }
    return {};
}

const VideoEffectProcessor* findVideoProcessor(std::string_view type)
{
    auto& p = processors();
    const std::shared_lock lock(p.mutex);
    const auto it = p.video.find(type);
    return it == p.video.end() ? nullptr : it->second.get(); // never removed: stays valid
}

std::optional<GpuPlan> gpuPlanFor(int inWidth, int inHeight, const model::Effect& effect, const EffectContext& ctx)
{
    GpuPlanFn fn = nullptr;
    {
        auto& p = processors();
        const std::shared_lock lock(p.mutex);
        const auto it = p.gpu.find(effect.type);
        fn = it == p.gpu.end() ? nullptr : it->second;
    }
    if (!fn || inWidth <= 0 || inHeight <= 0) {
        return std::nullopt;
    }
    return fn(inWidth, inHeight, effect, ctx);
}

std::vector<std::string> gpuCapableEffects()
{
    auto& p = processors();
    const std::shared_lock lock(p.mutex);
    std::vector<std::string> out;
    for (const auto& [type, fn] : p.gpu) {
        out.push_back(type);
    }
    return out;
}

std::vector<float> toPremultipliedFloat(const RgbaImage& img)
{
    std::vector<float> out(img.pixels.size());
    for (std::size_t i = 0; i < img.pixels.size(); i += 4) {
        const float a = img.pixels[i + 3] / 255.0f;
        out[i] = img.pixels[i] / 255.0f * a;
        out[i + 1] = img.pixels[i + 1] / 255.0f * a;
        out[i + 2] = img.pixels[i + 2] / 255.0f * a;
        out[i + 3] = a;
    }
    return out;
}

RgbaImage fromPremultipliedFloat(const std::vector<float>& v, int width, int height)
{
    RgbaImage out(width, height, 0, 0, 0, 0);
    if (v.size() < out.pixels.size()) {
        return out;
    }
    auto to8 = [](float x) { return static_cast<std::uint8_t>(std::clamp(x, 0.0f, 255.0f) + 0.5f); };
    for (std::size_t i = 0; i < out.pixels.size(); i += 4) {
        const float a = v[i + 3] * 255.0f;
        if (a < 0.5f) {
            continue;
        }
        out.pixels[i + 3] = to8(a);
        const float k = 255.0f / v[i + 3];
        out.pixels[i] = to8(v[i] * k);
        out.pixels[i + 1] = to8(v[i + 1] * k);
        out.pixels[i + 2] = to8(v[i + 2] * k);
    }
    return out;
}

const TransitionProcessor* findTransitionProcessor(std::string_view type)
{
    auto& p = processors();
    const std::shared_lock lock(p.mutex);
    const auto it = p.transitions.find(type);
    return it == p.transitions.end() ? nullptr : it->second.get();
}

const AudioGainDefinition* findAudioGain(std::string_view type)
{
    auto& p = processors();
    const std::shared_lock lock(p.mutex);
    const auto it = p.audio.find(type);
    return it == p.audio.end() ? nullptr : &it->second;
}

namespace {

struct GlobalHooks {
    std::mutex mutex;
    std::shared_ptr<GpuEffectBackend> gpu;
    EffectErrorHandler onError;
};

GlobalHooks& hooks()
{
    static GlobalHooks h;
    return h;
}

} // namespace

void setGpuBackend(std::shared_ptr<GpuEffectBackend> backend)
{
    const std::lock_guard lock(hooks().mutex);
    hooks().gpu = std::move(backend);
}

std::shared_ptr<GpuEffectBackend> gpuBackend()
{
    const std::lock_guard lock(hooks().mutex);
    return hooks().gpu;
}

void setEffectErrorHandler(EffectErrorHandler handler)
{
    const std::lock_guard lock(hooks().mutex);
    hooks().onError = std::move(handler);
}

void reportEffectError(const std::string& effectType, const std::string& message)
{
    EffectErrorHandler handler;
    {
        const std::lock_guard lock(hooks().mutex);
        handler = hooks().onError;
    }
    if (handler) {
        handler(effectType, message);
    }
}

void applyVideoEffects(EffectedImage& img, const std::vector<model::Effect>& effects, const EffectContext& ctx,
                       int* skipped, EffectTrace* trace)
{
    const std::shared_ptr<GpuEffectBackend> gpu = gpuBackend();
    if (trace) {
        trace->before = img;
        trace->after.clear();
    }
    img.stages.clear();
    for (const auto& e : effects) {
        if (e.enabled) {
            img.stages.push_back({e.id, img.image.width, img.image.height, img.offsetX, img.offsetY});
        }
        const VideoEffectProcessor* processor = e.enabled ? findVideoProcessor(e.type) : nullptr;
        if (e.enabled && !processor) {
            const model::EffectInfo* info = model::findEffectInfo(e.type);
            if (!info && skipped) { // unknown (e.g. a missing plugin); audio effects are not "skipped"
                ++*skipped;
            }
        }
        if (processor && !img.image.empty() && !processor->isIdentity(e)) {
            bool done = false;
            if (gpu && gpu->supports(e.type)) {
                try {
                    done = gpu->process(img, e, ctx);
                } catch (const std::exception& ex) {
                    reportEffectError(e.type, std::string("GPU: ") + ex.what());
                }
            }
            if (!done) {
                try {
                    processor->process(img, e, ctx);
                } catch (const std::exception& ex) {
                    // Out of memory and the like: this effect is left out of this frame,
                    // the others still run (the frame is never lost).
                    reportEffectError(e.type, ex.what());
                    if (skipped) {
                        ++*skipped;
                    }
                }
            }
        }
        if (trace) {
            trace->after.push_back(img);
        }
    }
}

double audioEffectGain(const std::vector<model::Effect>& effects)
{
    double gain = 1.0;
    for (const auto& e : effects) {
        if (!e.enabled) {
            continue;
        }
        if (const AudioGainDefinition* g = findAudioGain(e.type)) {
            const model::EffectParamInfo* p = model::findEffectInfo(e.type)->param(g->param);
            gain *= std::clamp(e.value(g->param, p ? p->defaultValue : 0.0), g->min, g->max) * g->scale;
        }
    }
    return gain;
}

} // namespace destiny::render
