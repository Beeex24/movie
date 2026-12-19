// 合成モード: the colour formulas and combining premultiplied pictures.

#include "destiny/render/FramePlan.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>

using namespace destiny;
using namespace destiny::render;
using model::BlendMode;
using Catch::Approx;

namespace {

std::array<double, 3> blend(BlendMode m, std::array<double, 3> b, std::array<double, 3> s)
{
    blendColor(m, b.data(), s.data());
    return b;
}

} // namespace

TEST_CASE("blend modes: separable formulas", "[blend]")
{
    const std::array<double, 3> b{0.2, 0.6, 0.9};
    const std::array<double, 3> s{0.5, 0.5, 0.25};
    auto check = [&](BlendMode m, auto f) {
        const auto r = blend(m, b, s);
        for (int k = 0; k < 3; ++k) {
            CHECK(r[static_cast<std::size_t>(k)] == Approx(f(b[static_cast<std::size_t>(k)], s[static_cast<std::size_t>(k)])));
        }
    };
    check(BlendMode::Normal, [](double, double cs) { return cs; });
    check(BlendMode::Add, [](double cb, double cs) { return std::min(1.0, cb + cs); });
    check(BlendMode::Subtract, [](double cb, double cs) { return std::max(0.0, cb - cs); });
    check(BlendMode::Multiply, [](double cb, double cs) { return cb * cs; });
    check(BlendMode::Screen, [](double cb, double cs) { return 1 - (1 - cb) * (1 - cs); });
    check(BlendMode::Overlay, [](double cb, double cs) { return cb < 0.5 ? 2 * cb * cs : 1 - 2 * (1 - cb) * (1 - cs); });
    check(BlendMode::Lighten, [](double cb, double cs) { return std::max(cb, cs); });
    check(BlendMode::Darken, [](double cb, double cs) { return std::min(cb, cs); });
    check(BlendMode::LinearBurn, [](double cb, double cs) { return std::max(0.0, cb + cs - 1); });
    check(BlendMode::LinearLight, [](double cb, double cs) { return std::clamp(cb + 2 * cs - 1, 0.0, 1.0); });
    check(BlendMode::Difference, [](double cb, double cs) { return std::abs(cb - cs); });
    CHECK(blend(BlendMode::Add, {0.8, 0, 0}, {0.8, 0, 0})[0] == 1.0); // saturates
}

TEST_CASE("blend modes: luminance and colour", "[blend]")
{
    auto lum = [](const std::array<double, 3>& c) { return 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2]; };
    const std::array<double, 3> red{1.0, 0.0, 0.0};
    const std::array<double, 3> grey{0.7, 0.7, 0.7};
    // 輝度: the object's brightness on the base's colour.
    const auto l = blend(BlendMode::Luminosity, red, grey);
    CHECK(lum(l) == Approx(0.7).margin(1e-9));
    CHECK(l[0] > l[1]); // still reddish
    // 色差: the object's colour at the base's brightness.
    const auto c = blend(BlendMode::Color, grey, red);
    CHECK(lum(c) == Approx(0.7).margin(1e-9));
    CHECK(c[0] > c[1]);
    CHECK(c[1] == Approx(c[2]));
    for (const auto& v : {l, c}) {
        for (double x : v) {
            CHECK(x >= 0.0);
            CHECK(x <= 1.0);
        }
    }
}

TEST_CASE("blend modes: combining pictures with alpha", "[blend]")
{
    RgbaImage canvas(4, 1, 100, 150, 200, 255);
    RgbaImage picture(4, 1, 0, 0, 0, 0);
    // Pixel 0: opaque white; 1: half transparent (premultiplied) grey 200; 2: empty.
    std::uint8_t* p = picture.pixel(0, 0);
    p[0] = p[1] = p[2] = p[3] = 255;
    p = picture.pixel(1, 0);
    p[0] = p[1] = p[2] = 100;
    p[3] = 128;

    RgbaImage multiplied = canvas;
    compositeBlended(multiplied, picture, BlendMode::Multiply);
    CHECK(multiplied.pixel(0, 0)[0] == 100); // x white = unchanged
    CHECK(multiplied.pixel(0, 0)[2] == 200);
    CHECK(multiplied.pixel(2, 0)[1] == 150); // nothing drawn there
    // Half: between the base and base x 0.78.
    const double half = 128.0 / 255.0;
    const double grey = 100.0 / 255.0 / half;
    CHECK(multiplied.pixel(1, 0)[0] == std::lround(255.0 * (half * (100 / 255.0) * grey + (1 - half) * (100 / 255.0))));
    CHECK(multiplied.pixel(1, 0)[3] == 255);

    RgbaImage added = canvas;
    compositeBlended(added, picture, BlendMode::Add);
    CHECK(added.pixel(0, 0)[0] == 255);
    RgbaImage diff = canvas;
    compositeBlended(diff, picture, BlendMode::Difference);
    CHECK(diff.pixel(0, 0)[0] == 155);
    CHECK(diff.pixel(0, 0)[2] == 55);

    // Normal is the usual "over".
    RgbaImage normal = canvas;
    RgbaImage over = canvas;
    compositeBlended(normal, picture, BlendMode::Normal);
    compositePremultiplied(over, picture);
    CHECK(normal.pixels == over.pixels);

    // On a transparent canvas every mode shows the picture itself.
    for (int m = 1; m < model::kBlendModeCount; ++m) {
        RgbaImage empty(4, 1, 0, 0, 0, 0);
        compositeBlended(empty, picture, static_cast<BlendMode>(m));
        INFO(m);
        CHECK(empty.pixel(0, 0)[0] == 255);
        CHECK(empty.pixel(1, 0)[3] == 128);
        CHECK(std::abs(empty.pixel(1, 0)[0] - 100) <= 1);
    }
}

TEST_CASE("auto scroll: from below the frame to above it", "[blend][auto-scroll]")
{
    CHECK(autoScrollOffset(0.0, 270, 30) == 150.0);
    CHECK(autoScrollOffset(0.5, 270, 30) == 0.0);
    CHECK(autoScrollOffset(1.0, 270, 30) == -150.0);
    CHECK(autoScrollOffset(2.0, 270, 30) == -150.0);
}
