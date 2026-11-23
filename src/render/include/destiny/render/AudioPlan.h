#pragma once

#include "destiny/model/Project.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <unordered_map>
#include <vector>

namespace destiny::render {

/// One audible clip, reduced to what mixing needs. Times are timeline times.
struct AudioClipRef {
    model::AssetId asset;
    Time start;           ///< timeline time of the clip's first sample
    Time end;             ///< exclusive
    Time sourceIn;        ///< source time at `start`
    Time fadeIn;          ///< length of the volume ramp at the start (0 = none)
    Time fadeOut;
    double gain = 1.0;    ///< constant part: track volume x clip volume x volume effects (when not keyframed)

    /// Keyframed volume factors (clip volume, volume effects), multiplied in:
    /// clamp(animation(clip frame), min, max) * scale. Evaluated per sample at
    /// fractional frames, so volume ramps are smooth.
    struct GainCurve {
        model::Animation animation;
        double scale = 1.0;
        double min = 0.0;
        double max = 4.0;
    };
    std::vector<GainCurve> curves;
    double framesPerSecond = 30.0; ///< converts time since `start` to clip frames
};

/// Everything the audio thread needs, copied from the document on the UI
/// thread (the audio thread never reads the Project).
struct AudioTimeline {
    int sampleRate = 48000;
    std::vector<AudioClipRef> clips;
    std::unordered_map<Uuid, std::filesystem::path> assetPaths;
};

/// Audio tracks that are not muted, enabled audio clips whose media is
/// available (Ready). Linked audio of a video is a normal audio clip.
[[nodiscard]] AudioTimeline buildAudioTimeline(const model::Project& project);

/// Volume factor at timeline time t: gain x fade-in ramp x fade-out ramp
/// (linear, sample-accurate; 0 at the clip's first/last instant).
[[nodiscard]] double gainAt(const AudioClipRef& clip, Time t);

/// Reads source audio: fills `out` with `frames` stereo frames of `asset`
/// starting at source time `sourceTime`. Returns false if unavailable.
using AudioSource = std::function<bool(const model::AssetId& asset, Time sourceTime, float* out, std::int64_t frames)>;

/// Mixes timeline samples [startSample, startSample + frames) into `out`
/// (interleaved stereo float, overwritten). Samples are clamped to [-1, 1].
void mixAudio(const AudioTimeline& timeline, std::int64_t startSample, std::int64_t frames, float* out,
              const AudioSource& source);

} // namespace destiny::render
