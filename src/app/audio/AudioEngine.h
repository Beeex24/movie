#pragma once

#include "destiny/render/AudioPlan.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace destiny::ui {

/// Plays the timeline's audio through the system audio device (miniaudio:
/// WASAPI on Windows) and provides the playback clock.
///
/// Threads:
///   UI thread      start / stop / setTimeline / position
///   feeder thread  mixes ahead (render::mixAudio + one AudioDecoder per
///                  asset) into a lock-free ring buffer (~250 ms)
///   device thread  miniaudio callback copies from the ring buffer and
///                  counts what was played — that count is the clock
///
/// The clock is what was actually handed to the device, so video follows
/// the audio the user hears (A/V sync). If the feeder falls behind, the
/// device plays silence and the clock does not advance (no drift).
///
/// Set DESTINY_AUDIO_BACKEND=null to use a silent device that still runs in
/// real time (tests, CI, machines without sound).
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    /// The audio of the document (copied on the UI thread). Takes effect for
    /// audio mixed after the call (at most ~250 ms later while playing).
    void setTimeline(std::shared_ptr<const render::AudioTimeline> timeline);

    /// Starts playing timeline sample `startSample` (at the timeline's sample
    /// rate). Opens/reopens the device as needed. False if no device works.
    bool start(std::int64_t startSample);
    void stop();
    [[nodiscard]] bool isRunning() const noexcept { return m_running.load(); }

    /// Timeline sample currently being played.
    [[nodiscard]] std::int64_t positionSamples() const noexcept;
    [[nodiscard]] int sampleRate() const noexcept { return m_deviceRate; }
    [[nodiscard]] const std::string& lastError() const noexcept { return m_error; }
    [[nodiscard]] std::string deviceName() const;
    [[nodiscard]] std::int64_t underruns() const noexcept { return m_underruns.load(); }

    /// Mixes timeline samples [start, start+frames) exactly as playback does
    /// (same decoders and mixer). Used by the feeder; exposed for tests and
    /// for export (Phase 9). Feeder-thread only while playing.
    void render(std::int64_t start, std::int64_t frames, float* out);

private:
    struct Device;
    bool ensureDevice(int sampleRate);
    void feederLoop();
    void mixChunkLocked(std::int64_t frames);
    static void onDeviceData(void* engine, float* out, std::uint32_t frames);

    std::unique_ptr<Device> m_device;
    int m_deviceRate = 0;
    std::string m_error;

    std::mutex m_timelineMutex;
    std::shared_ptr<const render::AudioTimeline> m_timeline;

    std::mutex m_feedMutex; ///< held while mixing / resetting the ring buffer
    std::condition_variable m_wake;
    std::thread m_feeder;
    bool m_quit = false;
    std::atomic<bool> m_running{false};
    std::int64_t m_nextSample = 0;   ///< feeder: next sample to mix
    std::int64_t m_startSample = 0;  ///< sample at which playback started
    std::atomic<std::int64_t> m_consumed{0};
    std::atomic<std::int64_t> m_underruns{0};

    struct Decoders;
    std::unique_ptr<Decoders> m_decoders; ///< feeder thread only
    std::vector<float> m_scratch;
};

} // namespace destiny::ui
