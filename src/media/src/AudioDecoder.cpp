#include "destiny/media/AudioDecoder.h"

#include "FFmpegUtil.h"

#include "destiny/core/MulDiv.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>

namespace destiny::media {

using namespace detail;

namespace {

struct SwrDeleter {
    void operator()(SwrContext* s) const noexcept { swr_free(&s); }
};
using SwrPtr = std::unique_ptr<SwrContext, SwrDeleter>;

/// Reading further ahead than this decodes forward instead of seeking.
constexpr std::int64_t kMaxForwardSeconds = 1;

} // namespace

struct AudioDecoder::Impl {
    FormatContextPtr fmt;
    CodecContextPtr dec;
    AVStream* stream = nullptr;
    int streamIndex = -1;
    int outRate = 0;
    std::int64_t startPts = 0;
    Rational timeBase;
    SwrPtr swr;
    PacketPtr packet{av_packet_alloc()};
    FramePtr frame{av_frame_alloc()};

    /// Decoded, converted samples (interleaved stereo) starting at sample index `bufferStart`.
    std::deque<float> buffer;
    std::int64_t bufferStart = 0;
    bool eof = false;
    bool flushed = false;
    bool positioned = false; ///< buffer reflects a known position
    Stats stats;

    std::int64_t bufferEnd() const { return bufferStart + static_cast<std::int64_t>(buffer.size() / 2); }

    bool makeResampler(std::string* error)
    {
        SwrContext* raw = nullptr;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        AVChannelLayout inLayout = dec->ch_layout;
        if (inLayout.order == AV_CHANNEL_ORDER_UNSPEC || inLayout.nb_channels <= 0) {
            av_channel_layout_default(&inLayout, std::max(1, dec->ch_layout.nb_channels));
        }
        const int rc = swr_alloc_set_opts2(&raw, &stereo, AV_SAMPLE_FMT_FLT, outRate, &inLayout, dec->sample_fmt,
                                           dec->sample_rate, 0, nullptr);
        swr.reset(raw);
        if (rc >= 0 && inLayout.nb_channels == 1) {
            // Mono plays at full level on both channels. FFmpeg's built-in
            // mono->stereo rematrix attenuates by 3 dB, so set the matrix
            // explicitly: [L] = 1.0 * mono, [R] = 1.0 * mono.
            const double matrix[2] = {1.0, 1.0};
            swr_set_matrix(swr.get(), matrix, 1);
        }
        if (rc < 0 || swr_init(swr.get()) < 0) {
            if (error) {
                *error = "音声の変換を初期化できません";
            }
            return false;
        }
        return true;
    }

    /// Output sample index of a decoded frame.
    std::int64_t sampleIndexOf(const AVFrame* f) const
    {
        std::int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        if (pts == AV_NOPTS_VALUE) {
            return bufferEnd(); // assume continuity
        }
        const Time t = Time::fromTimeBase(pts - startPts, timeBase).value_or(Time::zero());
        // Round to the nearest output sample.
        return mulDiv(t.ticks(), outRate, Time::kTicksPerSecond, Rounding::Nearest).value_or(0);
    }

    /// Decodes and converts the next chunk into the buffer. False at end.
    bool decodeMore(std::string* error)
    {
        while (true) {
            const int rc = avcodec_receive_frame(dec.get(), frame.get());
            if (rc == 0) {
                const std::int64_t at = sampleIndexOf(frame.get());
                const int maxOut = swr_get_out_samples(swr.get(), frame->nb_samples);
                std::vector<float> tmp(static_cast<std::size_t>(std::max(0, maxOut)) * 2);
                uint8_t* outPtr[1] = {reinterpret_cast<uint8_t*>(tmp.data())};
                const int got = swr_convert(swr.get(), outPtr, maxOut,
                                            const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                av_frame_unref(frame.get());
                if (got < 0) {
                    if (error) {
                        *error = "音声の変換に失敗しました";
                    }
                    return false;
                }
                if (!positioned) {
                    buffer.clear();
                    bufferStart = at;
                    positioned = true;
                } else if (at > bufferEnd() + 1) {
                    // Gap in the stream (e.g. discontinuity): fill with silence.
                    buffer.insert(buffer.end(), static_cast<std::size_t>(at - bufferEnd()) * 2, 0.0f);
                }
                buffer.insert(buffer.end(), tmp.begin(), tmp.begin() + got * 2);
                return true;
            }
            if (rc == AVERROR_EOF) {
                return false;
            }
            if (rc != AVERROR(EAGAIN)) {
                if (error) {
                    *error = errorString(rc);
                }
                return false;
            }
            if (flushed) {
                return false;
            }
            const int read = av_read_frame(fmt.get(), packet.get());
            if (read < 0) {
                avcodec_send_packet(dec.get(), nullptr);
                flushed = true;
                continue;
            }
            if (packet->stream_index == streamIndex) {
                avcodec_send_packet(dec.get(), packet.get());
            }
            av_packet_unref(packet.get());
        }
    }

    void seekTo(std::int64_t sample, std::string* error)
    {
        ++stats.seeks;
        // Seek a little earlier: audio packets are coarse and the decoder needs priming.
        const std::int64_t preroll = outRate / 10;
        const Time t = sampleToTime(std::max<std::int64_t>(0, sample - preroll), outRate).value_or(Time::zero());
        const std::int64_t target = t.toTimeBase(timeBase, Rounding::Floor).value_or(0) + startPts;
        av_seek_frame(fmt.get(), streamIndex, target, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec.get());
        makeResampler(error); // drop the resampler's internal delay line
        buffer.clear();
        positioned = false;
        eof = false;
        flushed = false;
    }
};

AudioDecoder::AudioDecoder() : m_impl(std::make_unique<Impl>()) {}
AudioDecoder::~AudioDecoder() = default;

std::unique_ptr<AudioDecoder> AudioDecoder::open(const std::filesystem::path& path, int outputSampleRate,
                                                 std::string* error)
{
    auto fail = [error](std::string msg) -> std::unique_ptr<AudioDecoder> {
        if (error) {
            *error = std::move(msg);
        }
        return nullptr;
    };
    OpenResult opened = openInput(path, nullptr);
    if (!opened.ctx) {
        return fail(opened.error);
    }
    std::unique_ptr<AudioDecoder> d(new AudioDecoder());
    Impl& m = *d->m_impl;
    m.fmt = std::move(opened.ctx);
    m.streamIndex = av_find_best_stream(m.fmt.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (m.streamIndex < 0) {
        return fail("音声がありません");
    }
    m.stream = m.fmt->streams[m.streamIndex];
    const AVCodec* codec = avcodec_find_decoder(m.stream->codecpar->codec_id);
    if (!codec) {
        return fail(std::string("デコーダがありません: ") + avcodec_get_name(m.stream->codecpar->codec_id));
    }
    m.dec.reset(avcodec_alloc_context3(codec));
    if (!m.dec || avcodec_parameters_to_context(m.dec.get(), m.stream->codecpar) < 0 ||
        avcodec_open2(m.dec.get(), codec, nullptr) < 0) {
        return fail("音声デコーダを開けません");
    }
    m.outRate = outputSampleRate > 0 ? outputSampleRate : m.dec->sample_rate;
    if (m.outRate <= 0) {
        return fail("サンプルレートが不明です");
    }
    m.startPts = m.stream->start_time != AV_NOPTS_VALUE ? m.stream->start_time : 0;
    m.timeBase = Rational::create(m.stream->time_base.num, m.stream->time_base.den).value_or(Rational());
    if (m.timeBase.num() <= 0) {
        return fail("タイムベースが不正です");
    }
    std::string err;
    if (!m.makeResampler(&err)) {
        return fail(err);
    }
    return d;
}

bool AudioDecoder::read(Time t, float* out, std::int64_t frames, std::string* error)
{
    Impl& m = *m_impl;
    std::fill(out, out + frames * 2, 0.0f);
    if (frames <= 0) {
        return true;
    }
    const std::int64_t want = timeToSample(t, m.outRate).value_or(0);
    const std::int64_t wantEnd = want + frames;
    if (wantEnd <= 0) {
        return true; // entirely before the start
    }

    const bool reachable = m.positioned && want >= m.bufferStart &&
                           want <= m.bufferEnd() + kMaxForwardSeconds * m.outRate;
    if (!reachable) {
        m.seekTo(want, error);
    }
    bool ok = true;
    while (!m.eof && (!m.positioned || m.bufferEnd() < wantEnd)) {
        std::string err;
        if (!m.decodeMore(&err)) {
            m.eof = true;
            if (!err.empty()) {
                ok = false;
                if (error) {
                    *error = err;
                }
            }
        }
    }
    // Copy the overlap of [want, wantEnd) with the buffer.
    const std::int64_t from = std::max(want, m.bufferStart);
    const std::int64_t to = std::min(wantEnd, m.bufferEnd());
    for (std::int64_t s = from; s < to; ++s) {
        const auto src = static_cast<std::size_t>((s - m.bufferStart) * 2);
        const auto dst = static_cast<std::size_t>((s - want) * 2);
        out[dst] = m.buffer[src];
        out[dst + 1] = m.buffer[src + 1];
    }
    // Keep a short history (cheap re-reads), drop the rest.
    const std::int64_t keepFrom = want - m.outRate / 4;
    if (keepFrom > m.bufferStart) {
        const auto drop = std::min<std::size_t>(m.buffer.size(), static_cast<std::size_t>(keepFrom - m.bufferStart) * 2);
        m.buffer.erase(m.buffer.begin(), m.buffer.begin() + static_cast<std::ptrdiff_t>(drop));
        m.bufferStart += static_cast<std::int64_t>(drop / 2);
    }
    return ok;
}

int AudioDecoder::sampleRate() const noexcept
{
    return m_impl->outRate;
}

int AudioDecoder::sourceChannels() const noexcept
{
    return m_impl->dec ? m_impl->dec->ch_layout.nb_channels : 0;
}

const AudioDecoder::Stats& AudioDecoder::stats() const noexcept
{
    return m_impl->stats;
}

Waveform computeWaveform(const std::filesystem::path& path, Time duration, int binsPerSecond,
                         const std::atomic<bool>* cancel)
{
    Waveform w;
    auto d = AudioDecoder::open(path, 0);
    if (!d || binsPerSecond <= 0 || duration.ticks() <= 0) {
        return w;
    }
    w.binsPerSecond = binsPerSecond;
    const int rate = d->sampleRate();
    const std::int64_t binFrames = std::max<std::int64_t>(1, rate / binsPerSecond);
    const std::int64_t totalFrames = timeToSample(duration, rate).value_or(0);
    const std::int64_t totalBins = (totalFrames + binFrames - 1) / binFrames;
    constexpr std::int64_t kChunkBins = 256;
    std::vector<float> chunk(static_cast<std::size_t>(binFrames * kChunkBins * 2));
    w.peaks.reserve(static_cast<std::size_t>(totalBins));
    for (std::int64_t bin = 0; bin < totalBins; bin += kChunkBins) {
        if (cancel && cancel->load()) {
            return {};
        }
        const std::int64_t bins = std::min(kChunkBins, totalBins - bin);
        const Time t = sampleToTime(bin * binFrames, rate).value_or(Time::zero());
        d->read(t, chunk.data(), bins * binFrames);
        for (std::int64_t b = 0; b < bins; ++b) {
            float peak = 0.0f;
            for (std::int64_t i = b * binFrames * 2; i < (b + 1) * binFrames * 2; ++i) {
                peak = std::max(peak, std::abs(chunk[static_cast<std::size_t>(i)]));
            }
            w.peaks.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(peak, 0.0f, 1.0f) * 255.0f)));
        }
    }
    return w;
}

} // namespace destiny::media
