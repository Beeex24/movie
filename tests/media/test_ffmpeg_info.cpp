#include "destiny/media/FFmpegInfo.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny::media;

TEST_CASE("FFmpeg libraries are linked and report versions", "[ffmpeg]")
{
    const auto libs = ffmpegLibraryVersions();
    REQUIRE(libs.size() == 5);
    for (const auto& lib : libs) {
        INFO(lib.name);
        CHECK_FALSE(lib.runtime.empty());
        CHECK(lib.majorMatches);
    }
    CHECK(ffmpegRuntimeIsCompatible());
}

TEST_CASE("FFmpeg license is detected", "[ffmpeg]")
{
    CHECK_FALSE(ffmpegLicenseText().empty());
    CHECK(ffmpegLicense() != FFmpegLicense::Unknown);
    CHECK(std::string(toString(FFmpegLicense::LGPL)) == "LGPL");
}
