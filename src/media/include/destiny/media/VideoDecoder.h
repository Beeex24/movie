#pragma once

#include "destiny/core/Image.h"
#include "destiny/core/Time.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace destiny::media {

/// Frame-accurate random access to the pictures of one media file
/// (video, still image, or the cover art of an audio file).
///
/// - frameAt(t) returns the frame that is on screen at source time t, i.e.
///   the frame with the largest presentation time <= t (t = 0 is the first
///   frame). Before the first frame it returns the first frame; past the end
///   it holds the last frame.
/// - Sequential requests (playback) continue decoding without seeking; a
///   backwards or far jump seeks to the previous keyframe and decodes forward,
///   so the result is exact even with B-frames and long GOPs.
/// - Not thread-safe: one decoder is used by one thread at a time.
class VideoDecoder {
public:
    struct Stats {
        int seeks = 0;
        int framesDecoded = 0;
    };

    /// Opens the file. Returns nullptr and sets `error` when it has no picture
    /// or cannot be decoded.
    [[nodiscard]] static std::unique_ptr<VideoDecoder> open(const std::filesystem::path& path,
                                                            std::string* error = nullptr);
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    /// The frame at source time `t`, converted to RGBA of outWidth x outHeight
    /// (display orientation: rotation is applied, so pass the display size).
    /// 0 for either dimension means the natural display size.
    [[nodiscard]] std::optional<RgbaImage> frameAt(Time t, int outWidth = 0, int outHeight = 0,
                                                   std::string* error = nullptr);

    /// Display size (rotation and pixel aspect applied).
    [[nodiscard]] int displayWidth() const noexcept;
    [[nodiscard]] int displayHeight() const noexcept;
    [[nodiscard]] bool isStill() const noexcept;
    [[nodiscard]] const Stats& stats() const noexcept;

private:
    VideoDecoder();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace destiny::media
