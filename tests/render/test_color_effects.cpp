// Effect phase 2: colour effects (色調補正・色調変更・単色化・色反転・色ずれ・特定色域変換).

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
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

/// One-pixel image.
RgbaImage px(int r, int g, int b, int a = 255)
{
    return RgbaImage(1, 1, static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b),
                     static_cast<std::uint8_t>(a));
}

EffectedImage run(RgbaImage img, const Effect& e, EffectContext ctx = {})
{
    EffectedImage out;
    out.image = std::move(img);
    applyVideoEffects(out, {e}, ctx);
    return out;
}

struct Px {
    int r, g, b, a;
};
Px at(const EffectedImage& img, int x = 0, int y = 0)
{
    const std::uint8_t* p = img.image.pixel(x, y);
    return {p[0], p[1], p[2], p[3]};
}

bool near(int a, int b, int tol = 1)
{
    return std::abs(a - b) <= tol;
}

double luma(const Px& p)
{
    return luma709(p.r, p.g, p.b);
}

bool identity(const Effect& e)
{
    return findVideoProcessor(e.type)->isIdentity(e);
}

RgbaImage colourful(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 255 / std::max(1, w - 1));
            p[1] = static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1));
            p[2] = static_cast<std::uint8_t>((x * 7 + y * 13) % 256);
            p[3] = static_cast<std::uint8_t>(x == 0 ? 0 : 255); // one transparent column
        }
    }
    return img;
}

} // namespace

TEST_CASE("colour effects are registered with descriptions and neutral-or-visible defaults", "[effects][color-effects]")
{
    for (const char* t : {et::kColor, et::kColorTone, et::kMonochrome, et::kInvert, et::kColorShift, et::kColorRange}) {
        INFO(t);
        const model::EffectInfo* info = model::findEffectInfo(t);
        REQUIRE(info);
        CHECK(info->category == model::EffectCategory::Color);
        CHECK(info->target == model::EffectTarget::Visual);
        CHECK_FALSE(info->description.empty());
        CHECK(model::validateEffectInfo(*info).empty());
        for (const auto& p : info->params) {
            CHECK_FALSE((p.description.empty() && p.type != model::EffectParamType::Bool));
        }
        // Transparent pixels stay transparent and every effect keeps the image valid.
        RgbaImage clear(3, 2, 0, 0, 0, 0);
        const EffectedImage out = run(clear, model::makeEffect(*info));
        for (std::size_t i = 3; i < out.image.pixels.size(); i += 4) {
            CHECK(out.image.pixels[i] == 0);
        }
    }
    // Adjustment effects change nothing at their defaults (and are skipped).
    CHECK(identity(fx(et::kColor)));
    CHECK(identity(fx(et::kColorTone)));
    // Effects whose purpose is a visible change do something when added.
    CHECK_FALSE(identity(fx(et::kMonochrome)));
    CHECK_FALSE(identity(fx(et::kInvert)));
    CHECK_FALSE(identity(fx(et::kColorShift)));
    CHECK_FALSE(identity(fx(et::kColorRange)));
}

TEST_CASE("color correction: RGB channels, temperature, tint; old projects look the same", "[effects][color-effects]")
{
    // Channel levels: -100 % removes the channel, +100 % doubles it.
    CHECK(at(run(px(200, 200, 200), fx(et::kColor, {{"red", -100}}))).r == 0);
    const Px doubled = at(run(px(100, 100, 100), fx(et::kColor, {{"blue", 100}})));
    CHECK(doubled.b == 200);
    CHECK(doubled.r == 100);

    // Temperature: warmer = more red than blue; grey keeps (about) its luminance.
    const Px warm = at(run(px(128, 128, 128), fx(et::kColor, {{"temperature", 60}})));
    CHECK(warm.r > warm.b + 20);
    CHECK(std::abs(luma(warm) - 128.0) <= 2.0);
    const Px cold = at(run(px(128, 128, 128), fx(et::kColor, {{"temperature", -60}})));
    CHECK(cold.b > cold.r + 20);
    // Tint: + is magenta (less green), - is green.
    const Px magenta = at(run(px(128, 128, 128), fx(et::kColor, {{"tint", 80}})));
    CHECK(magenta.g < magenta.r);
    CHECK(magenta.g < magenta.b);
    const Px green = at(run(px(128, 128, 128), fx(et::kColor, {{"tint", -80}})));
    CHECK(green.g > green.r);
    CHECK(whiteBalanceGains(0, 0) == std::array<double, 3>{1.0, 1.0, 1.0});

    // A colour effect saved by 0.11 (without the new parameters) gets neutral
    // values for them and renders exactly as before.
    Effect old = fx(et::kColor, {{"brightness", 20}, {"saturation", 150}, {"hue", 30}});
    Effect loaded = old;
    for (const char* k : {"red", "green", "blue", "temperature", "tint"}) {
        loaded.params.erase(k);
    }
    model::normalizeEffect(loaded);
    CHECK(loaded == old);
    ColorAdjust before; // the 0.11 computation
    before.brightness = 20;
    before.saturation = 150;
    before.hue = 30;
    RgbaImage expected = colourful(16, 9);
    adjustColor(expected, before);
    CHECK(run(colourful(16, 9), loaded).image.pixels == expected.pixels);
}

TEST_CASE("color tone: multiplicative brightness, hue, saturation, white balance", "[effects][color-effects]")
{
    const Px half = at(run(px(200, 100, 50), fx(et::kColorTone, {{"brightness", 50}})));
    CHECK(half.r == 100);
    CHECK(half.g == 50);
    CHECK(half.b == 25);
    CHECK(at(run(px(0, 0, 0), fx(et::kColorTone, {{"brightness", 200}}))).r == 0); // black stays black
    const Px grey = at(run(px(200, 60, 30), fx(et::kColorTone, {{"saturation", 0}})));
    CHECK(near(grey.r, grey.g));
    CHECK(near(grey.g, grey.b));
    const Px rotated = at(run(px(220, 40, 40), fx(et::kColorTone, {{"hue", 120}})));
    CHECK(rotated.g > rotated.r); // red -> green
    const Px warm = at(run(px(128, 128, 128), fx(et::kColorTone, {{"temperature", 50}})));
    CHECK(warm.r > warm.b);
}

TEST_CASE("monochrome: colour, strength, luminance, mix", "[effects][color-effects]")
{
    const double sepia = static_cast<double>(0xB08C64FFu);
    // Luminance kept: dark stays dark, bright stays bright, in the chosen hue.
    const Px dark = at(run(px(40, 40, 40), fx(et::kMonochrome, {{"color", sepia}})));
    const Px bright = at(run(px(200, 200, 200), fx(et::kMonochrome, {{"color", sepia}})));
    CHECK(std::abs(luma(dark) - 40.0) <= 2.0);
    CHECK(std::abs(luma(bright) - 200.0) <= 2.0);
    CHECK(dark.r > dark.b);
    CHECK(bright.r > bright.b);
    // Strength 0: plain black and white.
    const Px bw = at(run(px(250, 30, 30), fx(et::kMonochrome, {{"strength", 0}})));
    CHECK(near(bw.r, bw.g));
    CHECK(near(bw.g, bw.b));
    CHECK(std::abs(bw.r - luma709(250, 30, 30)) <= 1.0);
    // Luminance not kept: every pixel gets the colour itself.
    const Px flat = at(run(px(10, 10, 10), fx(et::kMonochrome, {{"preserveLuminance", 0}, {"color", sepia}})));
    CHECK(flat.r == 0xB0);
    CHECK(flat.g == 0x8C);
    CHECK(flat.b == 0x64);
    // Mix with the original.
    const Px half = at(run(px(10, 10, 10, 255), fx(et::kMonochrome, {{"preserveLuminance", 0}, {"color", sepia}, {"mix", 50}})));
    CHECK(near(half.r, (0xB0 + 10) / 2));
    CHECK(identity(fx(et::kMonochrome, {{"mix", 100}})));
    // Alpha is untouched.
    CHECK(at(run(px(100, 100, 100, 77), fx(et::kMonochrome))).a == 77);
}

TEST_CASE("invert: channels, strength, mix", "[effects][color-effects]")
{
    const Px all = at(run(px(10, 20, 30, 128), fx(et::kInvert)));
    CHECK(all.r == 245);
    CHECK(all.g == 235);
    CHECK(all.b == 225);
    CHECK(all.a == 128);
    const Px onlyRed = at(run(px(10, 20, 30), fx(et::kInvert, {{"green", 0}, {"blue", 0}})));
    CHECK(onlyRed.r == 245);
    CHECK(onlyRed.g == 20);
    CHECK(onlyRed.b == 30);
    CHECK(near(at(run(px(0, 0, 0), fx(et::kInvert, {{"strength", 50}}))).r, 128));
    CHECK(near(at(run(px(0, 0, 0), fx(et::kInvert, {{"mix", 25}}))).r, 191));
    CHECK(identity(fx(et::kInvert, {{"strength", 0}})));
    CHECK(identity(fx(et::kInvert, {{"red", 0}, {"green", 0}, {"blue", 0}})));
    // Applying it twice gives the original back.
    const RgbaImage src = colourful(8, 5);
    EffectedImage twice;
    twice.image = src;
    applyVideoEffects(twice, {fx(et::kInvert), fx(et::kInvert)}, {});
    CHECK(twice.image.pixels == src.pixels);
}

TEST_CASE("color shift: per-channel offsets, growth, scale, strength, keyframes", "[effects][color-effects]")
{
    // A white 2x1 object; only red moves 3 px right.
    Effect e = fx(et::kColorShift, {{"offsetR.x", 3}, {"offsetR.y", 0}, {"green", 0}, {"blue", 0}});
    EffectedImage out = run(RgbaImage(2, 1, 255, 255, 255, 255), e);
    REQUIRE(out.image.width == 2 + 2 * 3); // grows evenly, the centre stays
    CHECK(out.image.height == 1);
    CHECK(out.offsetX == 0.0);
    // Original at x = 3..4. Red copy at x = 6..7.
    const Px left = at(out, 3);
    CHECK(left.r == 0); // red moved away
    CHECK(left.g == 255);
    CHECK(left.a == 255);
    const Px right = at(out, 7);
    CHECK(right.r == 255);
    CHECK(right.g == 0);
    CHECK(right.a == 255);
    CHECK(at(out, 0).a == 0);
    CHECK(at(out, 5).a == 0); // the gap between

    // Object scale 2: offsets are in object pixels.
    EffectContext ctx;
    ctx.scaleX = 2.0;
    CHECK(run(RgbaImage(2, 1, 255, 255, 255, 255), e, ctx).image.width == 2 + 2 * 6);
    // Strength scales every offset; 0 = nothing to do.
    Effect halfStrength = e;
    halfStrength.params["strength"] = 50;
    CHECK(run(RgbaImage(2, 1, 255, 255, 255, 255), halfStrength).image.width == 2 + 2 * 2); // 1.5 -> 2 px margin
    Effect none = e;
    none.params["strength"] = 0;
    CHECK(identity(none));
    CHECK(identity(fx(et::kColorShift, {{"red", 0}, {"green", 0}, {"blue", 0}})));

    // Sub-pixel offsets blend between pixels (smooth animation).
    Effect sub = fx(et::kColorShift, {{"offsetR.x", 0.5}, {"offsetR.y", 0}, {"green", 0}, {"blue", 0}});
    const EffectedImage s = run(RgbaImage(1, 1, 255, 255, 255, 255), sub);
    REQUIRE(s.image.width == 3);
    CHECK(near(at(s, 1).r, 128, 2)); // half of the red stays here...
    CHECK(at(s, 1).g == 255);
    CHECK(near(at(s, 2).a, 128, 2)); // ...half moves to the next pixel
    CHECK(at(s, 2).r == 255);

    // Point components animate with keyframes.
    Effect anim = e;
    anim.animations["offsetR.x"].set({0, 0.0, model::Interpolation::Linear});
    anim.animations["offsetR.x"].set({10, 10.0, model::Interpolation::Linear});
    CHECK(model::effectAt(anim, 5).value("offsetR.x") == 5.0);
    CHECK(run(RgbaImage(2, 1, 255, 255, 255, 255), model::effectAt(anim, 5)).image.width == 2 + 2 * 5);
}

TEST_CASE("color range conversion: only the chosen colour range changes", "[effects][color-effects]")
{
    const Effect e = fx(et::kColorRange); // red -> blue, ±25°
    const Px red = at(run(px(200, 30, 30), e));
    CHECK(red.b > red.r + 80);
    const Px darkRed = at(run(px(120, 15, 15), e));
    CHECK(darkRed.b > darkRed.r); // shades of the colour change too...
    CHECK(luma(darkRed) < luma(red)); // ...and keep being darker
    const Px green = at(run(px(30, 200, 30), e));
    CHECK(green.r == 30);
    CHECK(green.g == 200);
    CHECK(green.b == 30);
    const Px grey = at(run(px(128, 128, 128), e));
    CHECK(grey.r == 128);
    CHECK(grey.b == 128);

    // Range edge: smooth (partly converted) vs hard.
    // Hue 40° (orange) is 15° outside the 25° range: within the soft edge.
    const Px soft = at(run(px(255, 170, 0), e));
    const Px hard = at(run(px(255, 170, 0), fx(et::kColorRange, {{"smoothness", 0}})));
    CHECK(soft.b > 0);
    CHECK(hard.r == 255);
    CHECK(hard.b == 0);
    // A wider range includes it fully.
    CHECK(at(run(px(255, 170, 0), fx(et::kColorRange, {{"hueRange", 45}}))).b > 150);
    // Strength.
    const Px halfway = at(run(px(200, 30, 30), fx(et::kColorRange, {{"strength", 50}})));
    CHECK(halfway.r < 200);
    CHECK(halfway.r > red.r);
    CHECK(identity(fx(et::kColorRange, {{"strength", 0}})));
}

TEST_CASE("colour effects give the same pixels with any number of threads", "[effects][color-effects]")
{
    const std::vector<Effect> chain = {
        fx(et::kColor, {{"temperature", 30}, {"red", 20}, {"contrast", 15}}),
        fx(et::kColorTone, {{"hue", 40}}),
        fx(et::kColorRange),
        fx(et::kMonochrome, {{"mix", 40}}),
        fx(et::kInvert, {{"strength", 30}}),
        fx(et::kColorShift),
    };
    const RgbaImage src = colourful(300, 120);
    const int saved = maxRenderThreads();
    setMaxRenderThreads(1);
    EffectedImage one;
    one.image = src;
    applyVideoEffects(one, chain, {});
    setMaxRenderThreads(8);
    EffectedImage many;
    many.image = src;
    applyVideoEffects(many, chain, {});
    setMaxRenderThreads(saved);
    CHECK(one.image.width == many.image.width);
    CHECK(one.image.pixels == many.image.pixels);
}
