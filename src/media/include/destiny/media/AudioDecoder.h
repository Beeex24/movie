#pragma once

#include "destiny/core/Time.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace destiny::media {

/// Sample-accurate audio reading from a media file, converted to
/// interleaved stereo float32 at a fixed output sample rate.
///
/// - read(t, n) returns the n stereo frames starting at source time t
///   (t = 0 is the start of the stream). Before the start and after the end
///   it returns silence, so callers never have to special-case edges.
/// - Consecutive reads (playback) continue decoding without seeking; a jump
///   backwards or more than a second ahead seeks and discards up to the exact
///   sample.
/// - Not thread-safe: one decoder is used by one thread at a time.
class AudioDecoder {
public:
    struct Stats {
        int seeks = 0;
    };

    /// outputSampleRate 0 = the stream's own rate.
    [[nodiscard]] static std::unique_ptr<AudioDecoder> open(const std::filesystem::path& path, int outputSampleRate,
                                                            std::string* error = nullptr);
    ~AudioDecoder();
    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    /// Fills out[0 .. 2*frames) (L, R, L, R ...). Returns false only on a
    /// decoding error (out is then filled with silence).
    bool read(Time t, float* out, std::int64_t frames, std::string* error = nullptr);

    [[nodiscard]] int sampleRate() const noexcept;
    [[nodiscard]] int sourceChannels() const noexcept;
    [[nodiscard]] const Stats& stats() const noexcept;

private:
    AudioDecoder();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// Peak levels for waveform display: one value per bin (0..255 = |sample|
/// 0..1, all channels mixed), `binsPerSecond` bins per second of audio.
struct Waveform {
    int binsPerSecond = 0;
    std::vector<std::uint8_t> peaks;
};

/// Decodes the first `duration` of the file once (pass the probed duration).
/// Blocking; call from a worker thread. Returns an empty waveform for files
/// without audio or on cancel.
[[nodiscard]] Waveform computeWaveform(const std::filesystem::path& path, Time duration, int binsPerSecond,
                                       const std::atomic<bool>* cancel = nullptr);

} // namespace destiny::media
