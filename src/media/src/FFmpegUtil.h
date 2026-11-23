#pragma once
// Internal to the media module. Never include from a public header.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace destiny::media::detail {

struct FormatContextDeleter {
    void operator()(AVFormatContext* ctx) const noexcept { avformat_close_input(&ctx); }
};
struct CodecContextDeleter {
    void operator()(AVCodecContext* ctx) const noexcept { avcodec_free_context(&ctx); }
};
struct FrameDeleter {
    void operator()(AVFrame* f) const noexcept { av_frame_free(&f); }
};
struct PacketDeleter {
    void operator()(AVPacket* p) const noexcept { av_packet_free(&p); }
};
struct SwsDeleter {
    void operator()(SwsContext* s) const noexcept { sws_freeContext(s); }
};

using FormatContextPtr = std::unique_ptr<AVFormatContext, FormatContextDeleter>;
using CodecContextPtr = std::unique_ptr<AVCodecContext, CodecContextDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;
using SwsPtr = std::unique_ptr<SwsContext, SwsDeleter>;

/// Human-readable message for an FFmpeg error code.
std::string errorString(int code);

/// UTF-8 path for FFmpeg. FFmpeg's file protocol converts UTF-8 to UTF-16 on
/// Windows, so Japanese and other non-ASCII paths work.
std::string toUtf8(const std::filesystem::path& path);

/// Result of opening a file: either a context or an error message.
struct OpenResult {
    FormatContextPtr ctx;
    std::string error;
    bool cancelled = false;
};

/// Opens and probes a file. `cancel` (may be null) aborts blocking I/O via
/// FFmpeg's interrupt callback; it must outlive the returned context.
OpenResult openInput(const std::filesystem::path& path, const std::atomic<bool>* cancel);

/// True for single-image demuxers (png_pipe, image2, ...).
bool isImageFormat(const AVFormatContext* ctx) noexcept;

/// Index of the primary moving-picture video stream (not cover art), or -1.
int findVideoStream(AVFormatContext* ctx) noexcept;
/// Index of an attached picture (cover art) stream, or -1.
int findAttachedPicture(const AVFormatContext* ctx) noexcept;

/// Makes `sws` convert `frame`'s YUV with the right matrix (BT.601 / 709 /
/// 2020, from the frame's tags; untagged video: 709 from 720 lines up, else
/// 601) and range (limited / full) into full-range RGB. No-op for RGB input.
void applyYuvColorspace(SwsContext* sws, const AVFrame* frame);

/// Clockwise display rotation (0/90/180/270) from the stream's display matrix.
int rotationOf(const AVStream* stream) noexcept;

} // namespace destiny::media::detail
