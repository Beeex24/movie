#include "TestMedia.h"

#include "destiny/media/MediaProbe.h"
#include "destiny/media/Thumbnail.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>

using namespace destiny;
using namespace destiny::media;
using destiny::test::mediaPath;

namespace {

ThumbnailResult thumb(const std::string& name, int w = 320, int h = 180)
{
    const auto p = mediaPath(name);
    DESTINY_REQUIRE_MEDIA(p);
    const ProbeResult probe = probeMedia(p);
    REQUIRE(probe.ok());
    return extractThumbnail(p, *probe.info, w, h);
}

/// testsrc2 is colourful: a correct decode is never a flat image.
bool hasVariedColour(const RgbaImage& img)
{
    const auto* px = img.pixels.data();
    for (std::size_t i = 4; i < img.pixels.size(); i += 4) {
        if (std::abs(px[i] - px[0]) > 40 || std::abs(px[i + 1] - px[1]) > 40 || std::abs(px[i + 2] - px[2]) > 40) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("fitInside keeps aspect ratio", "[thumbnail]")
{
    auto f = fitInside(1920, 1080, 320, 180);
    CHECK((f.width == 320 && f.height == 180));
    f = fitInside(1080, 1920, 320, 180);
    CHECK((f.width == 101 && f.height == 180));
    f = fitInside(4000, 10, 320, 180);
    CHECK((f.width == 320 && f.height == 1));
    f = fitInside(0, 10, 320, 180);
    CHECK(f.width == 0);
}

TEST_CASE("video thumbnails", "[thumbnail]")
{
    for (const char* name : {"video_ntsc.mp4", "video_25.mov", "video_24.mkv", "video_30.avi", "video_10s.mp4"}) {
        INFO(name);
        const ThumbnailResult r = thumb(name);
        INFO(r.error);
        REQUIRE(r.image);
        CHECK(r.image->height == 180);
        CHECK(r.image->width <= 320);
        CHECK(r.image->pixels.size() == static_cast<std::size_t>(r.image->width * r.image->height * 4));
        CHECK(hasVariedColour(*r.image));
    }
}

TEST_CASE("thumbnail applies rotation and pixel aspect", "[thumbnail]")
{
    const ThumbnailResult rotated = thumb("rotated_90.mp4");
    REQUIRE(rotated.image);
    CHECK(rotated.image->width == 135); // portrait 240x320 fitted into 320x180
    CHECK(rotated.image->height == 180);

    const ThumbnailResult ana = thumb("anamorphic.mkv");
    REQUIRE(ana.image);
    CHECK(ana.image->width == 320); // 640x240 display -> 320x120
    CHECK(ana.image->height == 120);
}

TEST_CASE("image and cover-art thumbnails", "[thumbnail]")
{
    for (const char* name : {"image.png", "image.jpg", "image.webp", "audio_cover.mp3"}) {
        INFO(name);
        const ThumbnailResult r = thumb(name);
        INFO(r.error);
        REQUIRE(r.image);
        CHECK(r.image->width == 320);
        CHECK(r.image->height == 180);
        CHECK(hasVariedColour(*r.image));
    }
}

TEST_CASE("audio without picture has no thumbnail and no error", "[thumbnail]")
{
    const ThumbnailResult r = thumb("audio.flac");
    CHECK_FALSE(r.image);
    CHECK(r.error.empty());
}
