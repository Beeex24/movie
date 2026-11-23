#include "destiny/media/Thumbnail.h"

#include "FFmpegUtil.h"

#include "destiny/core/MulDiv.h"

#include <algorithm>
#include <cstring>

namespace destiny::media {

namespace {

using namespace detail;

constexpr int kMaxPacketsToRead = 4000; // bounds the work on broken/odd files
constexpr std::int64_t kMaxSeekSeconds = 5;

/// Decodes frames until one at or after `targetPts` (stream time base) is
/// found. Returns the best frame obtained (possibly an earlier one).
FramePtr decodeRepresentativeFrame(AVFormatContext* fmt, AVCodecContext* dec, int streamIndex,
                                   std::int64_t targetPts, bool firstFrameIsEnough,
                                   const std::atomic<bool>* cancel, std::string& error)
{
    PacketPtr pkt(av_packet_alloc());
    FramePtr frame(av_frame_alloc());
    FramePtr best;
    if (!pkt || !frame) {
        error = "out of memory";
        return nullptr;
    }

    auto drain = [&]() -> bool { // returns true when done
        while (true) {
            const int rc = avcodec_receive_frame(dec, frame.get());
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
                return false;
            }
            if (rc < 0) {
                error = errorString(rc);
                return true;
            }
            best.reset(av_frame_clone(frame.get()));
            av_frame_unref(frame.get());
            if (firstFrameIsEnough || best->best_effort_timestamp == AV_NOPTS_VALUE ||
                best->best_effort_timestamp >= targetPts) {
                return true;
            }
        }
    };

    bool done = false;
    for (int i = 0; i < kMaxPacketsToRead && !done; ++i) {
        if (cancel && cancel->load()) {
            return nullptr;
        }
        const int rc = av_read_frame(fmt, pkt.get());
        if (rc < 0) {
            break; // EOF or read error: flush below
        }
        if (pkt->stream_index == streamIndex) {
            const int sent = avcodec_send_packet(dec, pkt.get());
            if (sent < 0 && sent != AVERROR(EAGAIN) && sent != AVERROR_INVALIDDATA) {
                error = errorString(sent);
                done = true;
            } else {
                done = drain();
            }
        }
        av_packet_unref(pkt.get());
    }
    if (!done) {
        avcodec_send_packet(dec, nullptr); // flush delayed frames
        drain();
    }
    if (best) {
        error.clear(); // a usable frame beats a late decode error
    } else if (error.empty()) {
        error = "フレームをデコードできませんでした";
    }
    return best;
}

} // namespace

Size2D fitInside(int srcW, int srcH, int maxW, int maxH) noexcept
{
    if (srcW <= 0 || srcH <= 0 || maxW <= 0 || maxH <= 0) {
        return {};
    }
    int w = maxW;
    auto h64 = mulDiv(srcH, maxW, srcW, Rounding::Nearest).value_or(maxH);
    int h = static_cast<int>(std::clamp<std::int64_t>(h64, 1, maxH));
    if (h64 > maxH) {
        h = maxH;
        w = static_cast<int>(std::clamp<std::int64_t>(mulDiv(srcW, maxH, srcH, Rounding::Nearest).value_or(maxW), 1, maxW));
    }
    return {std::max(1, w), std::max(1, h)};
}

ThumbnailResult extractThumbnail(const std::filesystem::path& path, const MediaInfo& info, int maxWidth,
                                 int maxHeight, const std::atomic<bool>* cancel)
{
    ThumbnailResult result;
    OpenResult opened = openInput(path, cancel);
    if (!opened.ctx) {
        result.cancelled = opened.cancelled;
        result.error = opened.error;
        return result;
    }
    AVFormatContext* fmt = opened.ctx.get();

    bool still = info.kind == MediaKind::Image;
    int streamIndex = findVideoStream(fmt);
    if (streamIndex < 0) {
        streamIndex = findAttachedPicture(fmt);
        still = true;
    }
    if (streamIndex < 0) {
        return result; // audio without cover art: no picture, not an error
    }
    AVStream* st = fmt->streams[streamIndex];

    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) {
        result.error = std::string("デコーダがありません: ") + avcodec_get_name(st->codecpar->codec_id);
        return result;
    }
    CodecContextPtr dec(avcodec_alloc_context3(codec));
    if (!dec) {
        result.error = "out of memory";
        return result;
    }
    int rc = avcodec_parameters_to_context(dec.get(), st->codecpar);
    if (rc >= 0) {
        dec->thread_count = 2; // several thumbnails run in parallel already
        rc = avcodec_open2(dec.get(), codec, nullptr);
    }
    if (rc < 0) {
        result.error = errorString(rc);
        return result;
    }

    // Choose and seek to the target time.
    std::int64_t targetPts = 0;
    if (!still && info.duration && info.duration->ticks() > 0) {
        const auto cap = *Time::fromSeconds(kMaxSeekSeconds);
        const Time target = Time::fromTicks(std::min(info.duration->ticks() / 10, cap.ticks()));
        const auto tb = Rational::create(st->time_base.num, st->time_base.den);
        if (tb) {
            targetPts = target.toTimeBase(*tb, Rounding::Floor).value_or(0);
            if (st->start_time != AV_NOPTS_VALUE) {
                targetPts += st->start_time;
            }
            if (targetPts > 0) {
                // Failure is harmless: decoding then simply starts at the beginning.
                av_seek_frame(fmt, streamIndex, targetPts, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(dec.get());
            }
        }
    }

    FramePtr frame = decodeRepresentativeFrame(fmt, dec.get(), streamIndex, targetPts, still, cancel,
                                               result.error);
    if (cancel && cancel->load()) {
        result.cancelled = true;
        result.error = "cancelled";
        return result;
    }
    if (!frame) {
        return result;
    }

    // Display geometry (non-square pixels + rotation).
    VideoStreamInfo geom;
    geom.width = frame->width;
    geom.height = frame->height;
    if (info.video) {
        geom.sampleAspectRatio = info.video->sampleAspectRatio;
        geom.rotationDegrees = still ? 0 : info.video->rotationDegrees;
    }
    const bool quarter = geom.rotationDegrees == 90 || geom.rotationDegrees == 270;
    // Fit in the un-rotated orientation, then rotate.
    const Size2D fit = quarter ? fitInside(geom.displayHeight(), geom.displayWidth(), maxHeight, maxWidth)
                               : fitInside(geom.displayWidth(), geom.displayHeight(), maxWidth, maxHeight);
    if (fit.width <= 0) {
        result.error = "画像サイズが不正です";
        return result;
    }

    SwsPtr sws(sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format), fit.width,
                              fit.height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!sws) {
        result.error = "画素形式を変換できません";
        return result;
    }
    applyYuvColorspace(sws.get(), frame.get());
    RgbaImage image;
    image.width = fit.width;
    image.height = fit.height;
    image.pixels.resize(static_cast<std::size_t>(fit.width) * static_cast<std::size_t>(fit.height) * 4);
    uint8_t* dst[4] = {image.pixels.data(), nullptr, nullptr, nullptr};
    int dstStride[4] = {fit.width * 4, 0, 0, 0};
    sws_scale(sws.get(), frame->data, frame->linesize, 0, frame->height, dst, dstStride);

    result.image = rotateImage(image, geom.rotationDegrees);
    result.error.clear();
    return result;
}

} // namespace destiny::media
