#include "destiny/render/AudioPlan.h"
#include "destiny/render/EffectDefinition.h"

#include "destiny/model/Animate.h"

#include "destiny/core/MulDiv.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace destiny::render {

using namespace destiny::model;

AudioTimeline buildAudioTimeline(const Project& project)
{
    AudioTimeline tl;
    tl.sampleRate = project.settings.sampleRate;
    const FrameRate& rate = project.settings.frameRate;
    const MediaLibrary& lib = project.assets();
    for (const Track& track : project.mainScene().timeline.tracks) {
        if (track.kind != TrackKind::Audio || track.muted) {
            continue;
        }
        for (const Clip& c : track.clips) {
            if (c.kind != ClipKind::Audio || !c.enabled || !c.asset) {
                continue;
            }
            const MediaAsset* asset = lib.find(*c.asset);
            if (!asset || asset->status != AssetStatus::Ready) {
                continue;
            }
            AudioClipRef ref;
            ref.asset = *c.asset;
            ref.start = frameToTime(c.start, rate).value_or(Time::zero());
            ref.end = frameToTime(c.end(), rate).value_or(ref.start);
            ref.sourceIn = c.sourceIn;
            ref.fadeIn = frameToTime(c.fade.inFrames, rate).value_or(Time::zero());
            ref.fadeOut = frameToTime(c.fade.outFrames, rate).value_or(Time::zero());
            ref.framesPerSecond = rate.rational().toDouble();
            ref.gain = track.volume;
            if (const Animation* a = animationOf(c, param::kVolume)) {
                ref.curves.push_back({*a, 1.0, 0.0, 4.0});
            } else {
                ref.gain *= c.volume;
            }
            // Audio effects that scale the volume (registered gains, e.g. 音量調整).
            for (const Effect& e : c.effects) {
                const AudioGainDefinition* g = e.enabled ? findAudioGain(e.type) : nullptr;
                if (!g) {
                    continue;
                }
                const auto it = e.animations.find(g->param);
                if (it != e.animations.end() && !it->second.empty()) {
                    ref.curves.push_back({it->second, g->scale, g->min, g->max});
                } else {
                    ref.gain *= std::clamp(e.value(g->param, 0.0), g->min, g->max) * g->scale;
                }
            }
            if (ref.gain <= 0.0) {
                continue;
            }
            tl.clips.push_back(ref);
            tl.assetPaths[asset->id] = asset->path;
        }
    }
    return tl;
}

double gainAt(const AudioClipRef& c, Time t)
{
    if (t < c.start || t >= c.end) {
        return 0.0;
    }
    double g = c.gain;
    if (!c.curves.empty()) {
        const double localFrame =
            static_cast<double>(t.ticks() - c.start.ticks()) / static_cast<double>(Time::kTicksPerSecond) *
            c.framesPerSecond;
        for (const auto& curve : c.curves) {
            g *= std::clamp(curve.animation.valueAt(localFrame), curve.min, curve.max) * curve.scale;
        }
    }
    if (c.fadeIn.ticks() > 0) {
        g *= std::clamp(static_cast<double>(t.ticks() - c.start.ticks()) / static_cast<double>(c.fadeIn.ticks()), 0.0, 1.0);
    }
    if (c.fadeOut.ticks() > 0) {
        g *= std::clamp(static_cast<double>(c.end.ticks() - t.ticks()) / static_cast<double>(c.fadeOut.ticks()), 0.0, 1.0);
    }
    return g;
}

void mixAudio(const AudioTimeline& tl, std::int64_t startSample, std::int64_t frames, float* out,
              const AudioSource& source)
{
    std::fill(out, out + frames * 2, 0.0f);
    if (frames <= 0 || tl.sampleRate <= 0) {
        return;
    }
    const int rate = tl.sampleRate;
    const std::int64_t endSample = startSample + frames;
    std::vector<float> buf;

    for (const AudioClipRef& c : tl.clips) {
        // First sample whose time is >= clip start, first sample >= clip end.
        const std::int64_t cs = mulDiv(c.start.ticks(), rate, Time::kTicksPerSecond, Rounding::Ceil).value_or(0);
        const std::int64_t ce = mulDiv(c.end.ticks(), rate, Time::kTicksPerSecond, Rounding::Ceil).value_or(0);
        const std::int64_t from = std::max(startSample, cs);
        const std::int64_t to = std::min(endSample, ce);
        if (from >= to) {
            continue;
        }
        const std::int64_t count = to - from;
        const Time fromTime = sampleToTime(from, rate).value_or(Time::zero());
        const Time sourceTime = c.sourceIn.checkedAdd(Time::fromTicks(fromTime.ticks() - c.start.ticks()))
                                    .value_or(c.sourceIn);
        buf.assign(static_cast<std::size_t>(count * 2), 0.0f);
        if (!source(c.asset, sourceTime, buf.data(), count)) {
            continue;
        }
        float* dst = out + (from - startSample) * 2;
        const bool constantGain = c.fadeIn.ticks() == 0 && c.fadeOut.ticks() == 0 && c.curves.empty();
        for (std::int64_t i = 0; i < count; ++i) {
            const double g = constantGain ? c.gain : gainAt(c, sampleToTime(from + i, rate).value_or(Time::zero()));
            dst[i * 2] += static_cast<float>(buf[static_cast<std::size_t>(i * 2)] * g);
            dst[i * 2 + 1] += static_cast<float>(buf[static_cast<std::size_t>(i * 2 + 1)] * g);
        }
    }
    for (std::int64_t i = 0; i < frames * 2; ++i) {
        out[i] = std::clamp(out[i], -1.0f, 1.0f);
    }
}

} // namespace destiny::render
