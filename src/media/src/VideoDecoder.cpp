#include "destiny/media/VideoDecoder.h"

#include "FFmpegUtil.h"

#include "destiny/core/MediaInfo.h"

#include <algorithm>

namespace destiny::media {

using namespace detail;

namespace {

/// Jumps further ahead than this are cheaper to do by seeking.
constexpr std::int64_t kMaxForwardDecodeSeconds = 2;

struct DecodedFrame {
    FramePtr frame;
    Time pts; ///< relative to the stream start
};

} // namespace

struct VideoDecoder::Impl {
    FormatContextPtr fmt;
    CodecContextPtr dec;
    AVStream* stream = nullptr;
    int streamIndex = -1;
    bool still = false;
    bool attachedPicture = false;
    std::int64_t startPts = 0;
    Rational timeBase;
    int rotation = 0;
    VideoStreamInfo geometry; // width/height/SAR/rotation for display size

    PacketPtr packet{av_packet_alloc()};
    std::optional<DecodedFrame> current; ///< last frame handed out (on screen)
    std::optional<DecodedFrame> pending; ///< decoded but later than the last request
    bool eof = false;
    bool flushed = false;
    std::optional<RgbaImage> stillImage;

    SwsContext* sws = nullptr; // via sws_getCachedContext
    Stats stats;

    ~Impl() { sws_freeContext(sws); }

    Time ptsOf(const AVFrame* f) const
    {
        std::int64_t pts = f->best_effort_timestamp;
        if (pts == AV_NOPTS_VALUE) {
            pts = f->pts;
        }
        if (pts == AV_NOPTS_VALUE) {
            // No timestamp at all: assume it follows the previous frame.
            return current ? current->pts : Time::zero();
        }
        return Time::fromTimeBase(pts - startPts, timeBase).value_or(Time::zero());
    }

    /// Decodes the next frame of the stream. False at end of stream.
    bool decodeNext(DecodedFrame& out, std::string* error)
    {
        FramePtr frame(av_frame_alloc());
        while (true) {
            const int rc = avcodec_receive_frame(dec.get(), frame.get());
            if (rc == 0) {
                ++stats.framesDecoded;
                out.pts = ptsOf(frame.get());
                out.frame = std::move(frame);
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
            // Feed the decoder.
            if (attachedPicture) {
                av_packet_unref(packet.get());
                av_packet_ref(packet.get(), &stream->attached_pic);
                avcodec_send_packet(dec.get(), packet.get());
                avcodec_send_packet(dec.get(), nullptr);
                flushed = true;
                continue;
            }
            const int read = av_read_frame(fmt.get(), packet.get());
            if (read < 0) {
                avcodec_send_packet(dec.get(), nullptr); // drain delayed (B-)frames
                flushed = true;
                continue;
            }
            if (packet->stream_index == streamIndex) {
                const int sent = avcodec_send_packet(dec.get(), packet.get());
                if (sent < 0 && sent != AVERROR(EAGAIN) && sent != AVERROR_INVALIDDATA && error) {
                    *error = errorString(sent);
                }
            }
            av_packet_unref(packet.get());
        }
    }

    void seekTo(Time t)
    {
        ++stats.seeks;
        std::int64_t target = t.toTimeBase(timeBase, Rounding::Floor).value_or(0) + startPts;
        av_seek_frame(fmt.get(), streamIndex, target, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec.get());
        current.reset();
        pending.reset();
        eof = false;
        flushed = false;
    }

    /// Advances until `current` is the frame on screen at t.
    bool advanceTo(Time t, std::string* error)
    {
        while (true) {
            if (pending) {
                if (pending->pts <= t || !current) {
                    current = std::move(pending);
                    pending.reset();
                    continue;
                }
                return true; // pending is in the future: current is on screen
            }
            if (eof) {
                return current.has_value();
            }
            DecodedFrame next;
            if (!decodeNext(next, error)) {
                eof = true;
                return current.has_value();
            }
            pending = std::move(next);
        }
    }

    std::optional<RgbaImage> convert(const AVFrame* f, int outW, int outH, std::string* error)
    {
        const bool quarter = rotation == 90 || rotation == 270;
        // Scale in stored orientation, then rotate.
        const int w = quarter ? outH : outW;
        const int h = quarter ? outW : outH;
        sws = sws_getCachedContext(sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h,
                                   AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) {
            if (error) {
                *error = "画素形式を変換できません";
            }
            return std::nullopt;
        }
        applyYuvColorspace(sws, f);
        RgbaImage img(w, h);
        uint8_t* dst[4] = {img.pixels.data(), nullptr, nullptr, nullptr};
        int stride[4] = {w * 4, 0, 0, 0};
        sws_scale(sws, f->data, f->linesize, 0, f->height, dst, stride);
        return rotateImage(img, rotation);
    }
};

VideoDecoder::VideoDecoder() : m_impl(std::make_unique<Impl>()) {}
VideoDecoder::~VideoDecoder() = default;

std::unique_ptr<VideoDecoder> VideoDecoder::open(const std::filesystem::path& path, std::string* error)
{
    auto fail = [error](std::string msg) -> std::unique_ptr<VideoDecoder> {
        if (error) {
            *error = std::move(msg);
        }
        return nullptr;
    };
    OpenResult opened = openInput(path, nullptr);
    if (!opened.ctx) {
        return fail(opened.error);
    }
    std::unique_ptr<VideoDecoder> d(new VideoDecoder());
    Impl& m = *d->m_impl;
    m.fmt = std::move(opened.ctx);
    m.streamIndex = findVideoStream(m.fmt.get());
    if (m.streamIndex < 0) {
        m.streamIndex = findAttachedPicture(m.fmt.get());
        m.attachedPicture = m.streamIndex >= 0;
    }
    if (m.streamIndex < 0) {
        return fail("映像がありません");
    }
    m.stream = m.fmt->streams[m.streamIndex];
    m.still = m.attachedPicture || isImageFormat(m.fmt.get());
    m.startPts = m.stream->start_time != AV_NOPTS_VALUE ? m.stream->start_time : 0;
    m.timeBase = Rational::create(m.stream->time_base.num, m.stream->time_base.den).value_or(Rational());
    if (m.timeBase.num() <= 0) {
        return fail("タイムベースが不正です");
    }
    m.rotation = m.still ? 0 : rotationOf(m.stream);

    const AVCodec* codec = avcodec_find_decoder(m.stream->codecpar->codec_id);
    if (!codec) {
        return fail(std::string("デコーダがありません: ") + avcodec_get_name(m.stream->codecpar->codec_id));
    }
    m.dec.reset(avcodec_alloc_context3(codec));
    if (!m.dec) {
        return fail("out of memory");
    }
    int rc = avcodec_parameters_to_context(m.dec.get(), m.stream->codecpar);
    if (rc >= 0) {
        m.dec->thread_count = 0; // let FFmpeg choose (frame threading for playback)
        rc = avcodec_open2(m.dec.get(), codec, nullptr);
    }
    if (rc < 0) {
        return fail(errorString(rc));
    }
    m.geometry.width = m.stream->codecpar->width;
    m.geometry.height = m.stream->codecpar->height;
    const AVRational sar = m.stream->codecpar->sample_aspect_ratio;
    if (sar.num > 0 && sar.den > 0) {
        m.geometry.sampleAspectRatio = Rational::create(sar.num, sar.den).value_or(Rational());
    }
    m.geometry.rotationDegrees = m.rotation;
    return d;
}

std::optional<RgbaImage> VideoDecoder::frameAt(Time t, int outWidth, int outHeight, std::string* error)
{
    Impl& m = *m_impl;
    if (outWidth <= 0 || outHeight <= 0) {
        outWidth = displayWidth();
        outHeight = displayHeight();
    }
    if (m.still) {
        if (!m.current) {
            DecodedFrame f;
            if (!m.decodeNext(f, error)) {
                if (error && error->empty()) {
                    *error = "画像をデコードできません";
                }
                return std::nullopt;
            }
            m.current = std::move(f);
        }
        return m.convert(m.current->frame.get(), outWidth, outHeight, error);
    }

    t = std::max(t, Time::zero());
    const bool needSeek = !m.current || t < m.current->pts ||
                          t.ticks() - m.current->pts.ticks() > kMaxForwardDecodeSeconds * Time::kTicksPerSecond;
    if (needSeek) {
        m.seekTo(t);
        if (!m.advanceTo(t, error)) {
            return std::nullopt;
        }
        // Inexact indexes can land after the target; step back once more.
        if (m.current->pts > t && t > Time::zero()) {
            const Time back = Time::fromTicks(std::max<std::int64_t>(0, t.ticks() - Time::kTicksPerSecond));
            m.seekTo(back);
            if (!m.advanceTo(t, error)) {
                return std::nullopt;
            }
        }
    } else if (!m.advanceTo(t, error)) {
        return std::nullopt;
    }
    return m.convert(m.current->frame.get(), outWidth, outHeight, error);
}

int VideoDecoder::displayWidth() const noexcept
{
    return std::max(1, m_impl->geometry.displayWidth());
}

int VideoDecoder::displayHeight() const noexcept
{
    return std::max(1, m_impl->geometry.displayHeight());
}

bool VideoDecoder::isStill() const noexcept
{
    return m_impl->still;
}

const VideoDecoder::Stats& VideoDecoder::stats() const noexcept
{
    return m_impl->stats;
}

} // namespace destiny::media
