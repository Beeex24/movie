#include "FFmpegUtil.h"

extern "C" {
#include <libavutil/display.h>
}

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace destiny::media::detail {

namespace {

int interruptCallback(void* opaque)
{
    const auto* flag = static_cast<const std::atomic<bool>*>(opaque);
    return (flag && flag->load(std::memory_order_relaxed)) ? 1 : 0;
}

} // namespace

std::string errorString(int code)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    if (av_strerror(code, buf, sizeof buf) < 0) {
        return "FFmpeg error " + std::to_string(code);
    }
    return buf;
}

std::string toUtf8(const std::filesystem::path& path)
{
    const std::u8string u8 = path.u8string();
    return {reinterpret_cast<const char*>(u8.data()), u8.size()};
}

OpenResult openInput(const std::filesystem::path& path, const std::atomic<bool>* cancel)
{
    OpenResult result;
    AVFormatContext* raw = avformat_alloc_context();
    if (!raw) {
        result.error = "out of memory";
        return result;
    }
    raw->interrupt_callback.callback = interruptCallback;
    raw->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancel);

    const std::string url = toUtf8(path);
    int rc = avformat_open_input(&raw, url.c_str(), nullptr, nullptr);
    if (rc < 0) {
        // avformat_open_input frees the context on failure.
        result.cancelled = cancel && cancel->load();
        result.error = errorString(rc);
        return result;
    }
    FormatContextPtr ctx(raw);

    rc = avformat_find_stream_info(ctx.get(), nullptr);
    if (rc < 0) {
        result.cancelled = cancel && cancel->load();
        result.error = errorString(rc);
        return result;
    }
    if (cancel && cancel->load()) {
        result.cancelled = true;
        result.error = "cancelled";
        return result;
    }
    result.ctx = std::move(ctx);
    return result;
}

bool isImageFormat(const AVFormatContext* ctx) noexcept
{
    if (!ctx || !ctx->iformat || !ctx->iformat->name) {
        return false;
    }
    const std::string_view name = ctx->iformat->name;
    return name == "image2" || (name.size() > 5 && name.substr(name.size() - 5) == "_pipe");
}

int findVideoStream(AVFormatContext* ctx) noexcept
{
    for (unsigned i = 0; i < ctx->nb_streams; ++i) {
        const AVStream* st = ctx->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            // Prefer FFmpeg's notion of the "best" stream when there are several.
            const int best = av_find_best_stream(ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
            if (best >= 0 && !(ctx->streams[best]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                return best;
            }
            return static_cast<int>(i);
        }
    }
    return -1;
}

int findAttachedPicture(const AVFormatContext* ctx) noexcept
{
    for (unsigned i = 0; i < ctx->nb_streams; ++i) {
        if (ctx->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int rotationOf(const AVStream* stream) noexcept
{
    const std::uint8_t* matrix = nullptr;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 29, 100)
    const AVPacketSideData* sd = av_packet_side_data_get(stream->codecpar->coded_side_data,
                                                         stream->codecpar->nb_coded_side_data,
                                                         AV_PKT_DATA_DISPLAYMATRIX);
    if (sd && sd->size >= 9 * sizeof(int32_t)) {
        matrix = sd->data;
    }
#else
    matrix = av_stream_get_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, nullptr);
#endif
    if (!matrix) {
        return 0;
    }
    int32_t m[9];
    std::memcpy(m, matrix, sizeof m);
    const double ccw = av_display_rotation_get(m);
    if (std::isnan(ccw)) {
        return 0;
    }
    // av_display_rotation_get returns counter-clockwise degrees.
    long cw = std::lround(-ccw) % 360;
    if (cw < 0) {
        cw += 360;
    }
    // Snap to the nearest quarter turn.
    const long snapped = ((cw + 45) / 90) * 90 % 360;
    return static_cast<int>(snapped);
}

void applyYuvColorspace(SwsContext* sws, const AVFrame* frame)
{
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(frame->format));
    if (!sws || !desc || (desc->flags & AV_PIX_FMT_FLAG_RGB) || (desc->flags & AV_PIX_FMT_FLAG_PAL)) {
        return;
    }
    int cs = frame->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    switch (frame->colorspace) {
    case AVCOL_SPC_BT709: cs = SWS_CS_ITU709; break;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M: cs = SWS_CS_ITU601; break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL: cs = SWS_CS_BT2020; break;
    case AVCOL_SPC_FCC: cs = SWS_CS_FCC; break;
    case AVCOL_SPC_SMPTE240M: cs = SWS_CS_SMPTE240M; break;
    default: break; // unspecified: guessed from the size above
    }
    const std::string name = desc->name ? desc->name : "";
    const int srcFull = frame->color_range == AVCOL_RANGE_JPEG || name.rfind("yuvj", 0) == 0 ? 1 : 0;
    sws_setColorspaceDetails(sws, sws_getCoefficients(cs), srcFull, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0,
                             1 << 16, 1 << 16);
}

} // namespace destiny::media::detail
