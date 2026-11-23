#pragma once

#include "destiny/core/FrameRate.h"
#include "destiny/core/Image.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <utility>
#include <string>
#include <vector>

namespace destiny::media {

/// An H.264 encoder this build may use.
struct H264Encoder {
    std::string name;  ///< FFmpeg encoder name, e.g. "h264_mf"
    std::string label; ///< user-facing
    bool hardware = false;
};

/// Known H.264 encoders in order of preference:
///   h264_nvenc, h264_qsv, h264_amf (GPU), h264_mf (Windows Media Foundation),
///   libopenh264 (Cisco, BSD), libx264 (GPL — development builds only).
/// Returns those present in `available` (encoder names of the FFmpeg build);
/// libx264 only when `gplBuild` (it can never be part of the LGPL product).
[[nodiscard]] std::vector<H264Encoder> orderH264Encoders(const std::vector<std::string>& available, bool gplBuild);

/// orderH264Encoders() for the FFmpeg build actually loaded. Being listed
/// does not guarantee that a hardware encoder opens (no GPU / driver): the
/// writer tries them in order.
[[nodiscard]] std::vector<H264Encoder> availableH264Encoders();

/// Settings for NVIDIA NVENC (h264_nvenc).
struct NvencSettings {
    enum class RateControl {
        Bitrate,         ///< variable bitrate around WriterSettings::videoBitrateKbps (predictable size)
        ConstantQuality, ///< constant quality "CQ" (size varies with the content)
    };
    enum class Multipass { Off, QuarterResolution, FullResolution };

    int preset = 5;      ///< p1 (fastest) .. p7 (best quality)
    RateControl rateControl = RateControl::Bitrate;
    int quality = 23;    ///< CQ value 1..51, lower = better (ConstantQuality)
    int bFrames = 2;     ///< 0..4 (B-frames need a Turing or newer GPU for best results)
    Multipass multipass = Multipass::QuarterResolution;
    bool spatialAq = true; ///< adaptive quantization: better detail in flat areas

    friend bool operator==(const NvencSettings&, const NvencSettings&) = default;
};

using EncoderOptions = std::vector<std::pair<std::string, std::string>>;

/// FFmpeg options for h264_nvenc (passed to avcodec_open2). Values are
/// clamped to their valid ranges. Pure function, testable without a GPU.
[[nodiscard]] EncoderOptions nvencOptions(const NvencSettings& settings, int videoBitrateKbps);

struct WriterSettings {
    std::filesystem::path path; ///< .mp4 file to create (overwritten)
    int width = 1920;           ///< even
    int height = 1080;          ///< even
    FrameRate frameRate = FrameRate::fps30();
    int videoBitrateKbps = 12000;
    /// Encoder name to use; empty = try availableH264Encoders() in order.
    std::string encoder;
    /// Extra FFmpeg options by encoder name; only the encoder that actually
    /// opens gets its entry (e.g. {"h264_nvenc", nvencOptions(...)}).
    std::map<std::string, EncoderOptions> encoderOptions;
    bool audio = true;
    int sampleRate = 48000;
    int audioBitrateKbps = 192;
};

/// Writes an MP4 file with one H.264 video stream (BT.709, limited range,
/// yuv420p/nv12) and one stereo AAC stream (FFmpeg's native, LGPL encoder).
///
/// Frames are written in order (frame n has pts n / frameRate); audio is
/// interleaved stereo float. Not thread-safe: use from one thread.
/// If the writer is destroyed without finish(), the file is left incomplete
/// (the caller deletes it).
class MediaWriter {
public:
    ~MediaWriter();
    MediaWriter(const MediaWriter&) = delete;
    MediaWriter& operator=(const MediaWriter&) = delete;

    /// Creates the file and opens the encoders. On failure returns null and a
    /// user-facing message (including why each encoder could not be used).
    static std::unique_ptr<MediaWriter> open(const WriterSettings& settings, std::string* error);

    /// One RGBA frame of exactly width x height.
    bool writeVideo(const RgbaImage& frame, std::string* error);
    /// `frames` stereo samples (2 floats each).
    bool writeAudio(const float* interleaved, std::int64_t frames, std::string* error);
    /// Flushes the encoders and completes the file.
    bool finish(std::string* error);

    [[nodiscard]] const std::string& videoEncoderName() const noexcept;
    [[nodiscard]] std::int64_t videoFramesWritten() const noexcept;
    [[nodiscard]] std::int64_t audioSamplesWritten() const noexcept;

private:
    MediaWriter();
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace destiny::media
