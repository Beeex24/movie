#include "TestMedia.h"

#include "destiny/media/MediaProbe.h"
#include "destiny/media/SupportedFormats.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>

using namespace destiny;
using namespace destiny::media;
using destiny::test::mediaPath;

namespace {
MediaInfo probeOk(const std::filesystem::path& p)
{
    DESTINY_REQUIRE_MEDIA(p);
    const ProbeResult r = probeMedia(p);
    INFO(r.error);
    REQUIRE(r.ok());
    return *r.info;
}
std::int64_t millis(const MediaInfo& info)
{
    REQUIRE(info.duration);
    return info.duration->ticks() / (Time::kTicksPerSecond / 1000);
}
} // namespace

TEST_CASE("supported extensions", "[probe]")
{
    CHECK(hasSupportedExtension("a.MP4"));
    CHECK(hasSupportedExtension("dir.with.dots/clip.mkv"));
    CHECK(hasSupportedExtension("x.JpEg"));
    CHECK_FALSE(hasSupportedExtension("readme.txt"));
    CHECK_FALSE(hasSupportedExtension("noext"));
    CHECK_FALSE(hasSupportedExtension(".mp4x"));
}

TEST_CASE("probe MP4 (29.97 fps, AAC stereo)", "[probe]")
{
    const MediaInfo info = probeOk(mediaPath("video_ntsc.mp4"));
    CHECK(info.kind == MediaKind::Video);
    REQUIRE(info.video);
    CHECK(info.video->codec == "mpeg4");
    CHECK(info.video->width == 320);
    CHECK(info.video->height == 240);
    REQUIRE(info.video->frameRate);
    CHECK(*info.video->frameRate == FrameRate::fps29_97()); // exact, not 29.97 double
    CHECK_FALSE(info.video->variableFrameRate);
    REQUIRE(info.audio);
    CHECK(info.audio->codec == "aac");
    CHECK(info.audio->sampleRate == 48000);
    CHECK(info.audio->channels == 2);
    CHECK(info.audio->channelLayout == "stereo");
    CHECK(std::abs(millis(info) - 2000) < 100);
    CHECK(info.fileSize > 0);
    CHECK(info.containerName.find("mp4") != std::string::npos);
}

TEST_CASE("probe MOV / MKV / AVI", "[probe]")
{
    const MediaInfo mov = probeOk(mediaPath("video_25.mov"));
    CHECK(mov.video->codec == "mjpeg");
    CHECK(*mov.video->frameRate == FrameRate::fps25());
    CHECK(mov.audio->codec == "pcm_s16le");

    const MediaInfo mkv = probeOk(mediaPath("video_24.mkv"));
    CHECK(mkv.video->codec == "ffv1");
    CHECK(*mkv.video->frameRate == FrameRate::fps24());
    CHECK(mkv.audio->codec == "flac");
    CHECK(mkv.audio->sampleRate == 44100);

    const MediaInfo avi = probeOk(mediaPath("video_30.avi"));
    CHECK(avi.kind == MediaKind::Video);
    CHECK(*avi.video->frameRate == FrameRate::fps30());
    CHECK_FALSE(avi.audio);
}

TEST_CASE("probe rotation and non-square pixels", "[probe]")
{
    const MediaInfo rotated = probeOk(mediaPath("rotated_90.mp4"));
    // Generated with a 90° counter-clockwise matrix = 270° clockwise.
    CHECK(rotated.video->rotationDegrees == 270);
    CHECK(rotated.video->displayWidth() == 240);
    CHECK(rotated.video->displayHeight() == 320);

    const MediaInfo ana = probeOk(mediaPath("anamorphic.mkv"));
    CHECK(ana.video->sampleAspectRatio == *Rational::create(2, 1));
    CHECK(ana.video->displayWidth() == 640);
    CHECK(ana.video->displayHeight() == 240);
}

TEST_CASE("probe audio formats", "[probe]")
{
    const MediaInfo wav = probeOk(mediaPath("audio_44k_mono.wav"));
    CHECK(wav.kind == MediaKind::Audio);
    CHECK(wav.audio->sampleRate == 44100);
    CHECK(wav.audio->channels == 1);
    CHECK(std::abs(millis(wav) - 1000) < 50);
    CHECK_FALSE(wav.video);

    CHECK(probeOk(mediaPath("audio.mp3")).audio->codec == "mp3");
    CHECK(probeOk(mediaPath("audio.aac")).audio->codec == "aac");
    CHECK(probeOk(mediaPath("audio.flac")).audio->codec == "flac");

    const MediaInfo cover = probeOk(mediaPath("audio_cover.mp3"));
    CHECK(cover.kind == MediaKind::Audio); // cover art does not make it a video
    CHECK(cover.hasAttachedPicture);
    CHECK(cover.videoStreamCount == 0);
}

TEST_CASE("probe images", "[probe]")
{
    for (const char* name : {"image.png", "image.jpg", "image.webp"}) {
        INFO(name);
        const MediaInfo img = probeOk(mediaPath(name));
        CHECK(img.kind == MediaKind::Image);
        REQUIRE(img.video);
        CHECK(img.video->width == 640);
        CHECK(img.video->height == 360);
        CHECK_FALSE(img.duration);
        CHECK_FALSE(img.video->frameRate);
    }
}

TEST_CASE("probe non-ASCII (Japanese) file name", "[probe]")
{
    const MediaInfo info = probeOk(mediaPath("日本語の素材.wav"));
    CHECK(info.kind == MediaKind::Audio);
}

TEST_CASE("probe failures are reported, not thrown", "[probe]")
{
    const auto broken = mediaPath("broken.mp4");
    DESTINY_REQUIRE_MEDIA(broken);
    const ProbeResult bad = probeMedia(broken);
    CHECK_FALSE(bad.ok());
    CHECK_FALSE(bad.error.empty());

    const ProbeResult missing = probeMedia(mediaPath("does_not_exist.mp4"));
    CHECK_FALSE(missing.ok());
    CHECK_FALSE(missing.error.empty());

    const ProbeResult dir = probeMedia(std::filesystem::path(DESTINY_TEST_MEDIA_DIR));
    CHECK_FALSE(dir.ok());
}

TEST_CASE("probe can be cancelled", "[probe]")
{
    const auto p = mediaPath("video_10s.mp4");
    DESTINY_REQUIRE_MEDIA(p);
    std::atomic<bool> cancel{true};
    const ProbeResult r = probeMedia(p, &cancel);
    CHECK_FALSE(r.ok());
    CHECK(r.cancelled);
}
