// Effect phase 5: light and staging effects (グロー・発光・拡散・フラッシュ・ワイプ).

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>

using namespace destiny;
using namespace destiny::render;
using model::Effect;
namespace et = model::effect_type;

namespace {

Effect fx(const char* type, std::initializer_list<std::pair<const char*, double>> values = {})
{
    const model::EffectInfo* info = model::findEffectInfo(type);
    REQUIRE(info);
    Effect e = model::makeEffect(*info);
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

EffectedImage run(const RgbaImage& img, const Effect& e, EffectContext ctx = {})
{
    EffectedImage out;
    out.image = img;
    applyVideoEffects(out, {e}, ctx);
    return out;
}

EffectContext at(double seconds, double remaining = 10.0)
{
    EffectContext c;
    c.localSeconds = seconds;
    c.remainingSeconds = remaining;
    return c;
}

bool identity(const Effect& e)
{
    return findVideoProcessor(e.type)->isIdentity(e);
}

/// Opaque dark picture with a bright white square in the middle.
RgbaImage brightSquare(int w, int h, int size)
{
    RgbaImage img(w, h, 20, 20, 20, 255);
    for (int y = (h - size) / 2; y < (h + size) / 2; ++y) {
        for (int x = (w - size) / 2; x < (w + size) / 2; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = 255;
        }
    }
    return img;
}

/// Transparent canvas with an opaque square (like text).
RgbaImage shape(int w, int h, int size, std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    RgbaImage img(w, h, 0, 0, 0, 0);
    for (int y = (h - size) / 2; y < (h + size) / 2; ++y) {
        for (int x = (w - size) / 2; x < (w + size) / 2; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = r;
            p[1] = g;
            p[2] = b;
            p[3] = 255;
        }
    }
    return img;
}

const std::uint8_t* px(const EffectedImage& img, int x, int y)
{
    return img.image.pixel(x, y);
}

} // namespace

TEST_CASE("light effects are registered in their categories", "[effects][light-effects]")
{
    for (const char* t : {et::kGlow, et::kEmission, et::kDiffuse, et::kFlash}) {
        INFO(t);
        REQUIRE(model::findEffectInfo(t));
        CHECK(model::findEffectInfo(t)->category == model::EffectCategory::Light);
    }
    REQUIRE(model::findEffectInfo(et::kWipe));
    CHECK(model::findEffectInfo(et::kWipe)->category == model::EffectCategory::Staging);
    for (const char* t : {et::kGlow, et::kEmission, et::kDiffuse, et::kFlash, et::kWipe}) {
        INFO(t);
        CHECK(model::validateEffectInfo(*model::findEffectInfo(t)).empty());
        CHECK_FALSE(model::findEffectInfo(t)->description.empty());
        // Fully transparent input stays fully transparent.
        const EffectedImage out = run(RgbaImage(6, 4, 0, 0, 0, 0), model::makeEffect(*model::findEffectInfo(t)), at(0.05));
        for (std::size_t i = 3; i < out.image.pixels.size(); i += 4) {
            CHECK(out.image.pixels[i] == 0);
        }
    }
}

TEST_CASE("glow: bright parts bloom in their colour, dark parts do not", "[effects][light-effects]")
{
    const RgbaImage src = brightSquare(60, 60, 10);
    const EffectedImage out = run(src, fx(et::kGlow, {{"radius", 10}}));
    REQUIRE(out.image.width > 60); // grows by the light, centre kept
    const int pad = (out.image.width - 60) / 2;
    CHECK(out.offsetX == 0.0);
    // Next to the square it is brighter than before; far away unchanged.
    CHECK(px(out, pad + 22, pad + 30)[0] > 40);
    CHECK(px(out, pad + 2, pad + 2)[0] == 20);
    CHECK(px(out, pad + 30, pad + 30)[0] == 255);
    // Threshold above the brightest pixel: nothing glows.
    const EffectedImage dull = run(src, fx(et::kGlow, {{"radius", 10}, {"threshold", 100}}));
    bool same = true;
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 60; ++x) {
            same = same && std::equal(src.pixel(x, y), src.pixel(x, y) + 4, px(dull, pad + x, pad + y));
        }
    }
    CHECK(same);
    CHECK(px(dull, 0, 0)[3] == 0);
    // Colour tints the light: red glow around a white square.
    const EffectedImage red = run(src, fx(et::kGlow, {{"radius", 10}, {"color", static_cast<double>(0xFF0000FFu)}}));
    const std::uint8_t* halo = px(red, pad + 22, pad + 30);
    CHECK(halo[0] > halo[1] + 10);
    // On a transparent object the light spills outside it.
    const EffectedImage spill = run(shape(30, 30, 10, 255, 255, 255), fx(et::kGlow, {{"radius", 8}, {"threshold", 0}}));
    const int sp = (spill.image.width - 30) / 2;
    CHECK(px(spill, sp + 8, sp + 15)[3] > 0);
    CHECK(px(spill, sp + 15, sp + 15)[3] == 255);
    // Stronger = brighter halo; mix 100 % = nothing.
    CHECK(px(run(src, fx(et::kGlow, {{"radius", 10}, {"strength", 300}})), pad + 22, pad + 30)[0] >
          px(out, pad + 22, pad + 30)[0]);
    CHECK(identity(fx(et::kGlow, {{"mix", 100}})));
    CHECK(identity(fx(et::kGlow, {{"strength", 0}})));
}

TEST_CASE("emission: a halo in the chosen colour around the object", "[effects][light-effects]")
{
    const RgbaImage src = shape(40, 40, 10, 255, 255, 255);
    const EffectedImage out = run(src, fx(et::kEmission, {{"range", 10}, {"color", static_cast<double>(0x00FF00FFu)}}));
    REQUIRE(out.image.width > 40);
    const int pad = (out.image.width - 40) / 2;
    const std::uint8_t* halo = px(out, pad + 12, pad + 20); // 3 px left of the square
    CHECK(halo[3] > 40);
    CHECK(halo[1] > halo[0] + 50); // green
    CHECK(px(out, pad + 20, pad + 20)[3] == 255);
    // Further away the halo gets weaker.
    CHECK(px(out, pad + 6, pad + 20)[3] < halo[3]);
    // A larger range reaches further.
    const EffectedImage wide = run(src, fx(et::kEmission, {{"range", 30}}));
    const int wp = (wide.image.width - 40) / 2;
    CHECK(px(wide, wp + 2, wp + 20)[3] > px(out, pad + 2, pad + 20)[3]);
    // Threshold: a dark object does not glow.
    const RgbaImage dark = shape(40, 40, 10, 30, 30, 30);
    const EffectedImage none = run(dark, fx(et::kEmission, {{"range", 10}, {"threshold", 50}}));
    const int np = (none.image.width - 40) / 2;
    CHECK(px(none, np + 12, np + 20)[3] == 0);
    CHECK(identity(fx(et::kEmission, {{"strength", 0}})));
}

TEST_CASE("diffuse: soft light screened over the picture, never darker", "[effects][light-effects]")
{
    const RgbaImage src = brightSquare(50, 50, 10);
    const EffectedImage out = run(src, fx(et::kDiffuse, {{"radius", 8}}));
    REQUIRE(out.image.width == 50); // size kept
    for (int y = 0; y < 50; ++y) {
        for (int x = 0; x < 50; ++x) {
            CHECK(px(out, x, y)[0] >= src.pixel(x, y)[0]); // screen never darkens
        }
    }
    CHECK(px(out, 18, 25)[0] > 25); // light spread next to the square
    CHECK(px(out, 25, 25)[0] == 255);
    // Strength and samples change the result; mix brings the original back.
    CHECK(run(src, fx(et::kDiffuse, {{"radius", 8}, {"strength", 150}})).image.pixels != out.image.pixels);
    CHECK(run(src, fx(et::kDiffuse, {{"radius", 8}, {"samples", 96}})).image.pixels != out.image.pixels);
    const EffectedImage half = run(src, fx(et::kDiffuse, {{"radius", 8}, {"mix", 50}}));
    CHECK(std::abs(px(half, 18, 25)[0] - (px(out, 18, 25)[0] + 20) / 2) <= 1);
    CHECK(identity(fx(et::kDiffuse, {{"strength", 0}})));
}

TEST_CASE("flash: hold, fade, start time", "[effects][light-effects]")
{
    const RgbaImage src(2, 2, 40, 80, 120, 200);
    const Effect e = fx(et::kFlash, {{"hold", 0.2}, {"fade", 0.4}, {"start", 1.0}});
    CHECK(px(run(src, e, at(0.5)), 0, 0)[0] == 40); // before the start
    const EffectedImage full = run(src, e, at(1.1));
    CHECK(full.image.pixel(0, 0)[0] == 255);
    CHECK(full.image.pixel(0, 0)[2] == 255);
    CHECK(full.image.pixel(0, 0)[3] == 200); // the shape is kept
    const EffectedImage halfway = run(src, e, at(1.4)); // half of the fade
    CHECK(std::abs(halfway.image.pixel(0, 0)[0] - (40 + 255) / 2) <= 1);
    CHECK(px(run(src, e, at(1.7)), 0, 0)[0] == 40); // over
    // Colour and strength.
    const EffectedImage red = run(src, fx(et::kFlash, {{"color", static_cast<double>(0xFF0000FFu)}, {"strength", 50}}),
                                  at(0.0));
    CHECK(std::abs(red.image.pixel(0, 0)[0] - (40 + 255) / 2) <= 1);
    CHECK(std::abs(red.image.pixel(0, 0)[1] - 40) <= 1);
    CHECK(identity(fx(et::kFlash, {{"strength", 0}})));
}

TEST_CASE("wipe: direction, speed, border, feather, in and out", "[effects][light-effects]")
{
    const RgbaImage src(100, 20, 255, 255, 255, 255);
    // Left to right, 1/s, no feather: at 0.5 s the left half is visible.
    const Effect hard = fx(et::kWipe, {{"feather", 0}});
    const EffectedImage half = run(src, hard, at(0.5));
    CHECK(half.image.pixel(10, 10)[3] == 255);
    CHECK(half.image.pixel(49, 10)[3] == 255);
    CHECK(half.image.pixel(51, 10)[3] == 0);
    CHECK(half.image.pixel(90, 10)[3] == 0);
    CHECK(run(src, hard, at(0.0)).image.pixel(0, 10)[3] == 0);   // nothing at the start
    CHECK(run(src, hard, at(1.0)).image.pixel(99, 10)[3] == 255); // all after one second
    // Right to left.
    const EffectedImage rtl = run(src, fx(et::kWipe, {{"feather", 0}, {"direction", 1}}), at(0.3));
    CHECK(rtl.image.pixel(95, 10)[3] == 255);
    CHECK(rtl.image.pixel(5, 10)[3] == 0);
    // Speed 0: stays at the border.
    const EffectedImage still = run(src, fx(et::kWipe, {{"feather", 0}, {"speed", 0}, {"border", 25}}), at(5.0));
    CHECK(still.image.pixel(20, 10)[3] == 255);
    CHECK(still.image.pixel(30, 10)[3] == 0);
    // Feather: a soft ramp instead of a hard edge.
    const EffectedImage soft = run(src, fx(et::kWipe, {{"feather", 20}}), at(0.5));
    int partial = 0;
    for (int x = 0; x < 100; ++x) {
        const int a = soft.image.pixel(x, 10)[3];
        partial += (a > 0 && a < 255) ? 1 : 0;
    }
    CHECK(partial >= 15);
    // Circle from the centre.
    const RgbaImage sq(60, 60, 255, 255, 255, 255);
    const EffectedImage circle = run(sq, fx(et::kWipe, {{"feather", 0}, {"direction", 4}, {"speed", 0}, {"border", 50}}));
    CHECK(circle.image.pixel(30, 30)[3] == 255);
    CHECK(circle.image.pixel(0, 0)[3] == 0);
    // Wipe out: counts towards the clip end.
    const Effect out = fx(et::kWipe, {{"feather", 0}, {"kind", 1}});
    CHECK(run(src, out, at(0.0, 3.0)).image.pixel(99, 10)[3] == 255); // long before the end: all visible
    const EffectedImage closing = run(src, out, at(5.0, 0.5));
    CHECK(closing.image.pixel(10, 10)[3] == 255);
    CHECK(closing.image.pixel(90, 10)[3] == 0);
    CHECK(run(src, out, at(5.0, 0.0)).image.pixel(10, 10)[3] == 0); // gone at the end
    // Colour is never touched, only the alpha.
    CHECK(half.image.pixel(10, 10)[0] == 255);
}

TEST_CASE("light effects give the same pixels with any number of threads", "[effects][light-effects]")
{
    RgbaImage src = brightSquare(120, 80, 20);
    src.pixel(3, 3)[3] = 100;
    const std::vector<Effect> chain = {fx(et::kGlow, {{"radius", 6}}), fx(et::kEmission, {{"range", 5}}),
                                       fx(et::kDiffuse, {{"radius", 5}}), fx(et::kFlash), fx(et::kWipe)};
    const EffectContext ctx = at(0.3);
    const int saved = maxRenderThreads();
    setMaxRenderThreads(1);
    EffectedImage one;
    one.image = src;
    applyVideoEffects(one, chain, ctx);
    setMaxRenderThreads(8);
    EffectedImage many;
    many.image = src;
    applyVideoEffects(many, chain, ctx);
    setMaxRenderThreads(saved);
    CHECK(one.image.pixels == many.image.pixels);
}
