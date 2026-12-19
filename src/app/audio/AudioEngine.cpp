#include "AudioEngine.h"

#include "destiny/media/AudioDecoder.h"

#include <miniaudio.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace destiny::ui {

namespace {

constexpr int kChannels = 2;
constexpr std::int64_t kChunkFrames = 1024;
/// Ring buffer length and the amount mixed before the device starts.
constexpr int kRingMilliseconds = 250;
constexpr int kPrefillMilliseconds = 120;

} // namespace

struct AudioEngine::Device {
    ma_context context{};
    ma_device device{};
    ma_pcm_rb ring{};
    bool contextOk = false;
    bool deviceOk = false;
    bool ringOk = false;

    ~Device()
    {
        if (deviceOk) {
            ma_device_uninit(&device);
        }
        if (ringOk) {
            ma_pcm_rb_uninit(&ring);
        }
        if (contextOk) {
            ma_context_uninit(&context);
        }
    }
};

struct AudioEngine::Decoders {
    struct Entry {
        std::filesystem::path path;
        std::unique_ptr<media::AudioDecoder> decoder;
        bool failed = false;
    };
    std::unordered_map<Uuid, Entry> byAsset;
    int rate = 0;

    media::AudioDecoder* get(const Uuid& asset, const std::filesystem::path& path, int sampleRate)
    {
        if (sampleRate != rate) {
            byAsset.clear();
            rate = sampleRate;
        }
        Entry& e = byAsset[asset];
        if (e.path != path || (!e.decoder && !e.failed)) {
            e.path = path;
            e.decoder = media::AudioDecoder::open(path, sampleRate);
            e.failed = !e.decoder;
        }
        return e.decoder.get();
    }
};

AudioEngine::AudioEngine() : m_decoders(std::make_unique<Decoders>())
{
    m_feeder = std::thread([this] { feederLoop(); });
}

AudioEngine::~AudioEngine()
{
    stop();
    {
        const std::lock_guard lock(m_feedMutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_feeder.join();
    m_device.reset();
}

void AudioEngine::setTimeline(std::shared_ptr<const render::AudioTimeline> timeline)
{
    const std::lock_guard lock(m_timelineMutex);
    m_timeline = std::move(timeline);
}

std::string AudioEngine::deviceName() const
{
    if (!m_device || !m_device->deviceOk) {
        return {};
    }
    char name[256] = {};
    ma_device_get_name(&m_device->device, ma_device_type_playback, name, sizeof name, nullptr);
    return name;
}

void AudioEngine::onDeviceData(void* engine, float* out, std::uint32_t frames)
{
    auto* self = static_cast<AudioEngine*>(engine);
    std::uint32_t done = 0;
    if (self->m_running.load(std::memory_order_acquire)) {
        ma_pcm_rb* rb = &self->m_device->ring;
        while (done < frames) {
            ma_uint32 n = frames - done;
            void* src = nullptr;
            if (ma_pcm_rb_acquire_read(rb, &n, &src) != MA_SUCCESS || n == 0) {
                break;
            }
            std::memcpy(out + done * kChannels, src, n * kChannels * sizeof(float));
            ma_pcm_rb_commit_read(rb, n);
            done += n;
        }
        self->m_consumed.fetch_add(done, std::memory_order_release);
        if (done < frames) {
            self->m_underruns.fetch_add(1, std::memory_order_relaxed);
        }
        self->m_wake.notify_one();
    }
    std::memset(out + done * kChannels, 0, (frames - done) * kChannels * sizeof(float));
}

bool AudioEngine::ensureDevice(int sampleRate)
{
    if (m_device && m_device->deviceOk && m_deviceRate == sampleRate) {
        return true;
    }
    m_device.reset();
    auto dev = std::make_unique<Device>();

    const char* backendEnv = std::getenv("DESTINY_AUDIO_BACKEND");
    const bool nullBackend = backendEnv && std::string(backendEnv) == "null";
    ma_backend nullOnly[] = {ma_backend_null};
    if (ma_context_init(nullBackend ? nullOnly : nullptr, nullBackend ? 1 : 0, nullptr, &dev->context) != MA_SUCCESS) {
        m_error = "音声システムを初期化できません";
        return false;
    }
    dev->contextOk = true;

    const auto ringFrames = static_cast<ma_uint32>(sampleRate * kRingMilliseconds / 1000);
    if (ma_pcm_rb_init(ma_format_f32, kChannels, ringFrames, nullptr, nullptr, &dev->ring) != MA_SUCCESS) {
        m_error = "音声バッファを確保できません";
        return false;
    }
    dev->ringOk = true;

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = kChannels;
    cfg.sampleRate = static_cast<ma_uint32>(sampleRate);
    cfg.periodSizeInMilliseconds = 10;
    cfg.pUserData = this;
    cfg.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 frames) {
        onDeviceData(d->pUserData, static_cast<float*>(out), frames);
    };
    if (ma_device_init(&dev->context, &cfg, &dev->device) != MA_SUCCESS) {
        m_error = "音声デバイスを開けません";
        return false;
    }
    dev->deviceOk = true;
    m_device = std::move(dev);
    m_deviceRate = sampleRate;
    m_error.clear();
    return true;
}

void AudioEngine::render(std::int64_t start, std::int64_t frames, float* out)
{
    std::shared_ptr<const render::AudioTimeline> tl;
    {
        const std::lock_guard lock(m_timelineMutex);
        tl = m_timeline;
    }
    if (!tl) {
        std::fill(out, out + frames * kChannels, 0.0f);
        return;
    }
    render::mixAudio(*tl, start, frames, out,
                     [&](const model::AssetId& asset, Time sourceTime, float* buf, std::int64_t n) {
                         const auto path = tl->assetPaths.find(asset);
                         if (path == tl->assetPaths.end()) {
                             return false;
                         }
                         media::AudioDecoder* d = m_decoders->get(asset, path->second, tl->sampleRate);
                         return d && d->read(sourceTime, buf, n);
                     });
}

void AudioEngine::mixChunkLocked(std::int64_t frames)
{
    m_scratch.resize(static_cast<std::size_t>(frames * kChannels));
    render(m_nextSample, frames, m_scratch.data());
    ma_pcm_rb* rb = &m_device->ring;
    std::int64_t written = 0;
    while (written < frames) {
        ma_uint32 n = static_cast<ma_uint32>(frames - written);
        void* dst = nullptr;
        if (ma_pcm_rb_acquire_write(rb, &n, &dst) != MA_SUCCESS || n == 0) {
            break;
        }
        std::memcpy(dst, m_scratch.data() + written * kChannels, n * kChannels * sizeof(float));
        ma_pcm_rb_commit_write(rb, n);
        written += n;
    }
    m_nextSample += written;
}

bool AudioEngine::start(std::int64_t startSample)
{
    stop();
    int rate = 48000;
    {
        const std::lock_guard lock(m_timelineMutex);
        if (m_timeline) {
            rate = m_timeline->sampleRate;
        }
    }
    {
        // Under the feeder's lock: the feeder never sees a half-built device.
        const std::lock_guard lock(m_feedMutex);
        if (!ensureDevice(rate)) {
            return false;
        }
        ma_pcm_rb_reset(&m_device->ring);
        m_startSample = startSample;
        m_nextSample = startSample;
        m_consumed.store(0);
        // Prefill so the device never starts on an empty buffer.
        const std::int64_t prefill = static_cast<std::int64_t>(rate) * kPrefillMilliseconds / 1000;
        mixChunkLocked(prefill);
        m_running.store(true, std::memory_order_release);
    }
    if (ma_device_start(&m_device->device) != MA_SUCCESS) {
        m_running.store(false);
        m_error = "音声デバイスを開始できません";
        return false;
    }
    m_wake.notify_all();
    return true;
}

void AudioEngine::stop()
{
    if (!m_running.exchange(false)) {
        return;
    }
    if (m_device && m_device->deviceOk) {
        ma_device_stop(&m_device->device); // returns after the last callback
    }
    const std::lock_guard lock(m_feedMutex); // wait for a chunk being mixed
}

std::int64_t AudioEngine::positionSamples() const noexcept
{
    return m_startSample + m_consumed.load(std::memory_order_acquire);
}

void AudioEngine::feederLoop()
{
    std::unique_lock lock(m_feedMutex);
    while (!m_quit) {
        const bool canWrite = m_running.load() && m_device &&
                              ma_pcm_rb_available_write(&m_device->ring) >= static_cast<ma_uint32>(kChunkFrames);
        if (!canWrite) {
            // Woken by the device callback when it has drained some audio.
            m_wake.wait_for(lock, std::chrono::milliseconds(5));
            continue;
        }
        mixChunkLocked(kChunkFrames);
    }
}

} // namespace destiny::ui
