#pragma once

#include "destiny/core/FrameRate.h"
#include "destiny/core/Rational.h"
#include "destiny/core/Time.h"

#include <cstdint>
#include <optional>
#include <string>

namespace destiny {

/// Plain description of a media file, produced by the media module (FFmpeg)
/// and stored by the model. Contains no FFmpeg types so that the model stays
/// independent of FFmpeg.
enum class MediaKind {
    Video, ///< has a moving-picture stream (may also have audio)
    Audio, ///< audio only (a cover-art picture may be attached)
    Image, ///< single still image
};

struct VideoStreamInfo {
    std::string codec;        ///< "h264"
    std::string codecLongName;
    int width = 0;            ///< coded width in pixels
    int height = 0;
    Rational sampleAspectRatio; ///< 0/1 when unknown (treat as square)
    std::optional<FrameRate> frameRate;
    bool variableFrameRate = false;
    std::string pixelFormat;  ///< "yuv420p"
    int rotationDegrees = 0;  ///< clockwise display rotation: 0, 90, 180 or 270
    std::int64_t bitRate = 0; ///< bits/s, 0 if unknown
    std::int64_t frameCount = 0; ///< 0 if unknown

    /// Size as displayed: rotation applied, non-square pixels stretched.
    [[nodiscard]] int displayWidth() const noexcept;
    [[nodiscard]] int displayHeight() const noexcept;
};

struct AudioStreamInfo {
    std::string codec;
    std::string codecLongName;
    int sampleRate = 0;
    int channels = 0;
    std::string channelLayout; ///< "stereo", "5.1"
    std::string sampleFormat;  ///< "fltp"
    std::int64_t bitRate = 0;
};

struct MediaInfo {
    MediaKind kind = MediaKind::Video;
    std::string containerName;     ///< "mov,mp4,m4a,3gp,3g2,mj2"
    std::string containerLongName; ///< "QuickTime / MOV"
    std::optional<Time> duration;  ///< nullopt for still images / unknown
    std::uint64_t fileSize = 0;
    std::int64_t bitRate = 0;
    std::optional<VideoStreamInfo> video; ///< primary video stream (also set for images)
    std::optional<AudioStreamInfo> audio; ///< primary audio stream
    int videoStreamCount = 0; ///< excluding attached pictures
    int audioStreamCount = 0;
    bool hasAttachedPicture = false; ///< e.g. MP3 cover art
};

} // namespace destiny
