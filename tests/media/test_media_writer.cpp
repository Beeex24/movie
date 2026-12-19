#include "destiny/media/AudioDecoder.h"
#include "destiny/media/MediaProbe.h"
#include "destiny/media/MediaWriter.h"
#include "destiny/media/VideoDecoder.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <random>

using namespace destiny;
using namespace destiny::media;

namespace {

struct TempDir {
    std::filesystem::path path;
    TempDir()
    {
        std::mt19937_64 rng(std::random_device{}());
        path = std::filesystem::temp_directory_path() / ("destiny_writer_" + std::to_string(rng()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

/// Flat grey frame whose level encodes the frame number.
RgbaImage frameFor(int n, int w, int h)
{
    const auto v = static_cast<std::uint8_t>(20 + n * 3);
    RgbaImage img(w, h, v, v, v, 255);
    // A red square in the top-left corner to check colour handling.
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = 220;
            p[1] = 30;
            p[2] = 30;
        }
    }
    // A saturated colour patch: wrong YUV matrices (601 vs 709) shift it visibly.
    for (int y = h - 64; y < h; ++y) {
        for (int x = w - 64; x < w; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = 40;
            p[1] = 160;
            p[2] = 220;
        }
    }
    return img;
}

/// True when some H.264 encoder actually opens here (a listed GPU or Media
/// Foundation encoder may be unusable, e.g. on a CI server without them).
bool canEncodeH264()
{
    static const bool ok = [] {
        WriterSettings probe;
        probe.path = std::filesystem::temp_directory_path() / "destiny_encoder_probe.mp4";
        probe.width = 64;
        probe.height = 64;
        probe.audio = false;
        std::string error;
        bool opened = MediaWriter::open(probe, &error) != nullptr;
        std::error_code ec;
        std::filesystem::remove(probe.path, ec);
        return opened;
    }();
    return ok;
}

bool requireEncoder()
{
    return canEncodeH264();
}

} // namespace

TEST_CASE("H.264 encoder choice never uses GPL encoders in LGPL builds", "[writer]")
{
    const std::vector<std::string> all = {"libx264", "h264_mf", "libopenh264", "h264_nvenc", "h264_amf", "h264_qsv"};
    const auto lgpl = orderH264Encoders(all, false);
    REQUIRE(lgpl.size() == 5);
    CHECK(lgpl[0].name == "h264_nvenc"); // GPU first
    CHECK(lgpl[0].hardware);
    CHECK(lgpl[3].name == "h264_mf");
    CHECK(lgpl[4].name == "libopenh264");
    for (const auto& e : lgpl) {
        CHECK(e.name != "libx264");
    }
    const auto gpl = orderH264Encoders(all, true);
    CHECK(gpl.back().name == "libx264"); // development builds only, and last
    CHECK(orderH264Encoders({"mpeg4", "h264_vaapi"}, true).empty()); // unknown / unsupported wrappers are ignored
}

TEST_CASE("writes an MP4 that decodes back to the same frames and sound", "[writer]")
{
    if (!requireEncoder()) {
        SKIP("no H.264 encoder in this FFmpeg build");
    }
    TempDir dir;
    WriterSettings s;
    s.path = dir.path / u8"書き出し テスト.mp4";
    s.width = 320;
    s.height = 240;
    s.frameRate = *FrameRate::create(30000, 1001);
    s.videoBitrateKbps = 4000;
    std::string error;
    auto w = MediaWriter::open(s, &error);
    INFO(error);
    REQUIRE(w);
    CHECK_FALSE(w->videoEncoderName().empty());

    const int frames = 60;
    const int rate = s.sampleRate;
    // 1 kHz sine at half scale, written in uneven chunks like the exporter does.
    std::int64_t written = 0;
    const std::int64_t totalSamples = 2 * rate; // ~2.002 s of video, 2 s of sound
    for (int n = 0; n < frames; ++n) {
        REQUIRE(w->writeVideo(frameFor(n, s.width, s.height), &error));
        const std::int64_t until = std::min<std::int64_t>(totalSamples, (n + 1) * 1601);
        std::vector<float> chunk(static_cast<std::size_t>((until - written) * 2));
        for (std::int64_t i = written; i < until; ++i) {
            const float v = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 1000.0 * static_cast<double>(i) / rate));
            chunk[static_cast<std::size_t>((i - written) * 2)] = v;
            chunk[static_cast<std::size_t>((i - written) * 2 + 1)] = v;
        }
        REQUIRE(w->writeAudio(chunk.data(), until - written, &error));
        written = until;
    }
    CHECK(w->videoFramesWritten() == frames);
    CHECK(w->audioSamplesWritten() == written);
    REQUIRE(w->finish(&error));
    w.reset();

    const ProbeResult probe = probeMedia(s.path);
    INFO(probe.error);
    REQUIRE(probe.ok());
    const MediaInfo& info = *probe.info;
    REQUIRE(info.video);
    CHECK(info.video->codec == "h264");
    CHECK(info.video->width == 320);
    CHECK(info.video->height == 240);
    REQUIRE(info.video->frameRate);
    CHECK(*info.video->frameRate == *FrameRate::create(30000, 1001));
    REQUIRE(info.audio);
    CHECK(info.audio->codec == "aac");
    CHECK(info.audio->sampleRate == 48000);
    CHECK(info.audio->channels == 2);
    REQUIRE(info.duration);
    CHECK(std::abs(info.duration->toSecondsApprox() - 2.002) < 0.05);

    // Every frame comes back in order (grey level = frame number), colours survive.
    auto dec = VideoDecoder::open(s.path, &error);
    REQUIRE(dec);
    for (int n : {0, 1, 2, 30, 58, 59}) {
        const auto img = dec->frameAt(*frameToTime(n, s.frameRate));
        REQUIRE(img);
        const std::uint8_t* mid = img->pixel(160, 120);
        INFO("frame " << n << " grey " << int(mid[0]));
        CHECK(std::abs(int(mid[0]) - (20 + n * 3)) <= 3);
        const std::uint8_t* red = img->pixel(12, 12);
        CHECK(red[0] > 190);
        CHECK(red[1] < 60);
        const std::uint8_t* patch = img->pixel(s.width - 32, s.height - 32);
        CHECK(std::abs(int(patch[0]) - 40) <= 6);
        CHECK(std::abs(int(patch[1]) - 160) <= 6);
        CHECK(std::abs(int(patch[2]) - 220) <= 6);
    }

    // The sound has the right level (AAC is lossy: compare RMS, not samples).
    auto adec = AudioDecoder::open(s.path, 48000, &error);
    REQUIRE(adec);
    std::vector<float> pcm(48000 * 2);
    REQUIRE(adec->read(*Time::fromSeconds(0) /*start*/, pcm.data(), 48000, &error));
    double sum = 0;
    for (std::size_t i = 24000 * 2; i < 48000 * 2; i += 2) {
        sum += static_cast<double>(pcm[i]) * pcm[i];
    }
    const double rms = std::sqrt(sum / 24000.0);
    CHECK(std::abs(rms - 0.5 / std::sqrt(2.0)) < 0.02);
}

TEST_CASE("writer reports clear errors", "[writer]")
{
    if (!requireEncoder()) {
        SKIP("no H.264 encoder in this FFmpeg build");
    }
    TempDir dir;
    WriterSettings s;
    s.width = 320;
    s.height = 240;
    std::string error;
    s.path = dir.path / "odd.mp4";
    s.width = 321;
    CHECK_FALSE(MediaWriter::open(s, &error));
    CHECK(error.find("2 の倍数") != std::string::npos);

    s.width = 320;
    s.path = dir.path / "no_such_folder" / "x.mp4";
    CHECK_FALSE(MediaWriter::open(s, &error));
    CHECK_FALSE(error.empty());

    s.path = dir.path / "x.mp4";
    s.encoder = "does_not_exist";
    CHECK_FALSE(MediaWriter::open(s, &error));
    CHECK(error.find("does_not_exist") != std::string::npos);

    s.encoder.clear();
    auto w = MediaWriter::open(s, &error);
    REQUIRE(w);
    CHECK_FALSE(w->writeVideo(RgbaImage(100, 100), &error)); // wrong size
}

TEST_CASE("NVENC settings map to FFmpeg options", "[writer][nvenc]")
{
    auto value = [](const EncoderOptions& o, const std::string& key) -> std::string {
        for (const auto& [k, v] : o) {
            if (k == key) {
                return v;
            }
        }
        return "<none>";
    };
    NvencSettings s; // defaults: P5, VBR at the given bitrate, 2 B-frames, quarter-res 2-pass, AQ
    EncoderOptions o = nvencOptions(s, 12000);
    CHECK(value(o, "preset") == "p5");
    CHECK(value(o, "rc") == "vbr");
    CHECK(value(o, "b") == "12000000");
    CHECK(value(o, "maxrate") == "18000000");
    CHECK(value(o, "bf") == "2");
    CHECK(value(o, "multipass") == "qres");
    CHECK(value(o, "spatial_aq") == "1");
    CHECK(value(o, "cq") == "<none>");

    s.rateControl = NvencSettings::RateControl::ConstantQuality;
    s.quality = 19;
    s.preset = 9;     // clamped to p7
    s.bFrames = -3;   // clamped to 0
    s.multipass = NvencSettings::Multipass::Off;
    s.spatialAq = false;
    o = nvencOptions(s, 12000);
    CHECK(value(o, "preset") == "p7");
    CHECK(value(o, "cq") == "19");
    CHECK(value(o, "b") == "0");
    CHECK(value(o, "maxrate") == "<none>");
    CHECK(value(o, "bf") == "0");
    CHECK(value(o, "multipass") == "disabled");
    CHECK(value(o, "spatial_aq") == "0");
}

TEST_CASE("per-encoder options only reach their encoder", "[writer][nvenc]")
{
    if (!requireEncoder()) {
        SKIP("no H.264 encoder in this FFmpeg build");
    }
    TempDir dir;
    WriterSettings s;
    s.path = dir.path / "opts.mp4";
    s.width = 128;
    s.height = 72;
    s.audio = false;
    // NVENC options must not disturb whichever encoder really opens here,
    // and unknown options are reported (log) rather than failing.
    s.encoderOptions["h264_nvenc"] = nvencOptions(NvencSettings{}, 4000);
    s.encoderOptions["libx264"] = {{"preset", "ultrafast"}, {"no_such_option", "1"}};
    std::string error;
    auto w = MediaWriter::open(s, &error);
    INFO(error);
    REQUIRE(w);
    for (int i = 0; i < 5; ++i) {
        REQUIRE(w->writeVideo(RgbaImage(128, 72, 50, 60, 70, 255), &error));
    }
    REQUIRE(w->finish(&error));
}
