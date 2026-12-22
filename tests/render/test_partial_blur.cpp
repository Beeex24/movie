// 部分ぼかし: blur or pixelate inside / outside a region with a soft edge.

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Effects.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>

using namespace destiny;
using namespace destiny::render;
using model::Effect;

namespace {

Effect partial(std::initializer_list<std::pair<const char*, double>> values)
{
    registerBuiltinEffects();
    const model::EffectInfo* info = model::findEffectInfo(model::effect_type::kPartialBlur);
    REQUIRE(info);
    Effect e = model::makeEffect(*info);
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

RgbaImage checker(int w, int h, int cell)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = ((x / cell + y / cell) % 2) ? 230 : 20;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        }
    }
    return img;
}

RgbaImage run(const RgbaImage& img, const Effect& e)
{
    EffectedImage out;
    out.image = img;
    applyVideoEffects(out, {e}, {});
    return out.image;
}

bool samePixel(const RgbaImage& a, const RgbaImage& b, int x, int y)
{
    for (int c = 0; c < 4; ++c) {
        if (a.pixel(x, y)[c] != b.pixel(x, y)[c]) {
            return false;
        }
    }
    return true;
}

/// Largest difference between neighbours along a row segment (a sharp checker: ~210).
int contrast(const RgbaImage& img, int y, int x0, int x1)
{
    int m = 0;
    for (int x = x0; x < x1; ++x) {
        m = std::max(m, std::abs(int(img.pixel(x, y)[0]) - int(img.pixel(x + 1, y)[0])));
    }
    return m;
}

} // namespace

TEST_CASE("partial blur: inside, outside, sizes kept", "[partial-blur]")
{
    const model::EffectInfo* info = model::findEffectInfo(model::effect_type::kPartialBlur);
    registerBuiltinEffects();
    info = model::findEffectInfo(model::effect_type::kPartialBlur);
    REQUIRE(info);
    CHECK(info->category == model::EffectCategory::Blur);
    CHECK(info->param("center")->previewHandle);
    const RgbaImage img = checker(200, 160, 4);
    // A 80 px circle in the middle, no soft edge.
    const RgbaImage in = run(img, partial({{"width", 80}, {"height", 80}, {"feather", 0}, {"strength", 8}}));
    REQUIRE(in.width == 200);
    REQUIRE(in.height == 160);
    CHECK(contrast(in, 80, 95, 105) < 40);       // blurred at the centre
    CHECK(samePixel(in, img, 5, 5));              // untouched far away
    CHECK(samePixel(in, img, 100, 20));           // just outside the circle (radius 40, centre at y 80)
    CHECK(contrast(in, 10, 90, 110) > 200);
    // Outside instead: the centre stays sharp, the rest is blurred.
    const RgbaImage out = run(img, partial({{"width", 80}, {"height", 80}, {"feather", 0}, {"strength", 8}, {"area", 1}}));
    CHECK(samePixel(out, img, 100, 80));
    CHECK(contrast(out, 10, 20, 40) < 40);
    // Nothing to do at strength 0.
    CHECK(run(img, partial({{"strength", 0}})).pixels == img.pixels);
}

TEST_CASE("partial blur: mosaic, rectangle, rotation, soft edge, centre", "[partial-blur]")
{
    RgbaImage img(200, 160);
    for (int y = 0; y < 160; ++y) {
        for (int x = 0; x < 200; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x);
            p[1] = static_cast<std::uint8_t>(y);
            p[2] = 100;
            p[3] = 255;
        }
    }
    // Mosaic in a rectangle: 10 px squares of one colour.
    const RgbaImage m = run(img, partial({{"method", 1}, {"shape", 1}, {"width", 100}, {"height", 60}, {"feather", 0}, {"strength", 10}}));
    CHECK(samePixel(m, m, 90, 80));
    CHECK(m.pixel(90, 80)[0] == m.pixel(99, 80)[0]); // same square (90..99)
    CHECK(m.pixel(90, 80)[0] != m.pixel(100, 80)[0]); // next square
    CHECK(m.pixel(90, 80)[0] == 95);                  // the square's average
    CHECK(samePixel(m, img, 30, 80));                 // outside the 100 px wide rectangle
    // Moved centre: the region follows it.
    const RgbaImage moved = run(img, partial({{"method", 1}, {"shape", 1}, {"width", 40}, {"height", 40}, {"feather", 0},
                                              {"strength", 10}, {"center.x", -70}, {"center.y", -50}}));
    CHECK(moved.pixel(31, 31)[0] == moved.pixel(38, 31)[0]);
    CHECK(samePixel(moved, img, 100, 80));
    // Rotation 45°: a corner direction of the square now reaches further along the axis.
    const RgbaImage turned = run(img, partial({{"method", 1}, {"shape", 1}, {"width", 60}, {"height", 60}, {"feather", 0},
                                               {"strength", 10}, {"rotation", 45}}));
    CHECK_FALSE(samePixel(turned, img, 100 + 38, 80)); // 30 * sqrt(2) = 42 along x
    // Soft edge: half way at the outline.
    const RgbaImage hard = run(img, partial({{"method", 1}, {"width", 80}, {"height", 80}, {"feather", 0}, {"strength", 40}}));
    const RgbaImage soft = run(img, partial({{"method", 1}, {"width", 80}, {"height", 80}, {"feather", 30}, {"strength", 40}}));
    // At the bottom of the outline (100, 120): green = y; the 40 px square above averages 99.5.
    const int orig = img.pixel(100, 119)[1], full = hard.pixel(100, 119)[1], edge = soft.pixel(100, 119)[1];
    CHECK(std::abs(full - orig) > 15);           // fully replaced just inside, without a soft edge
    CHECK(std::abs(edge - orig) > 3);            // partly replaced at the soft edge
    CHECK(std::abs(edge - orig) < std::abs(full - orig) - 3);
}

TEST_CASE("partial blur keeps transparent edges clean", "[partial-blur]")
{
    // A white disc on transparent: blurring must not darken it.
    RgbaImage img(120, 120, 0, 0, 0, 0);
    for (int y = 0; y < 120; ++y) {
        for (int x = 0; x < 120; ++x) {
            if (std::hypot(x - 60.0, y - 60.0) < 30) {
                std::uint8_t* p = img.pixel(x, y);
                p[0] = p[1] = p[2] = p[3] = 255;
            }
        }
    }
    const RgbaImage b = run(img, partial({{"width", 200}, {"height", 200}, {"strength", 10}}));
    for (int x = 20; x < 100; ++x) {
        const std::uint8_t* p = b.pixel(x, 60);
        if (p[3] > 10) {
            CHECK(p[0] > 245);
        }
    }
    CHECK(b.pixel(60 + 33, 60)[3] > 0);   // the edge softened outwards
    CHECK(b.pixel(60 + 33, 60)[3] < 255);
}
