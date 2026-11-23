#include "destiny/core/MediaInfo.h"
#include "destiny/core/Uuid.h"

#include <catch2/catch_test_macros.hpp>

#include <unordered_set>

using namespace destiny;

TEST_CASE("Uuid generation, formatting and parsing", "[uuid]")
{
    const Uuid nil;
    CHECK(nil.isNull());
    CHECK(nil.toString() == "00000000-0000-0000-0000-000000000000");

    std::unordered_set<Uuid> seen;
    for (int i = 0; i < 2000; ++i) {
        const Uuid id = Uuid::generate();
        REQUIRE_FALSE(id.isNull());
        const std::string s = id.toString();
        REQUIRE(s.size() == 36);
        CHECK(s[14] == '4');                          // version 4
        CHECK(std::string("89ab").find(s[19]) != std::string::npos); // RFC variant
        CHECK(Uuid::parse(s) == id);
        CHECK(seen.insert(id).second);
    }
    CHECK(Uuid::parse("1B4E28BA-2FA1-41D2-883F-0016D3CCA427")->toString() == "1b4e28ba-2fa1-41d2-883f-0016d3cca427");
    CHECK_FALSE(Uuid::parse(""));
    CHECK_FALSE(Uuid::parse("1b4e28ba2fa141d2883f0016d3cca427"));
    CHECK_FALSE(Uuid::parse("1b4e28ba-2fa1-41d2-883f-0016d3cca42g"));
    CHECK_FALSE(Uuid::parse("1b4e28ba_2fa1-41d2-883f-0016d3cca427"));
}

TEST_CASE("VideoStreamInfo display size", "[mediainfo]")
{
    VideoStreamInfo v;
    v.width = 1920;
    v.height = 1080;
    CHECK(v.displayWidth() == 1920);
    CHECK(v.displayHeight() == 1080);
    v.rotationDegrees = 90;
    CHECK(v.displayWidth() == 1080);
    CHECK(v.displayHeight() == 1920);
    v.rotationDegrees = 0;
    v.width = 720;
    v.height = 480;
    v.sampleAspectRatio = *Rational::create(32, 27); // NTSC 16:9 anamorphic
    CHECK(v.displayWidth() == 853);
    CHECK(v.displayHeight() == 480);
}
