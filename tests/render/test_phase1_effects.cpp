// 追加開発 Phase 1: クロマキー, ルミナンスキー, マスク, ディスプレイスメントマップ,
// トーンカーブ, レベル補正, LUT, and the track matte compositing.

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/FramePlan.h"

#include "../../src/render/src/effects/BuiltinEffects.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace destiny;
using namespace destiny::render;
using model::Effect;
using Catch::Approx;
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

RgbaImage solid(int w, int h, int r, int g, int b, int a = 255)
{
    return RgbaImage(w, h, static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b),
                     static_cast<std::uint8_t>(a));
}

void put(RgbaImage& img, int x, int y, int r, int g, int b, int a = 255)
{
    std::uint8_t* p = img.pixel(x, y);
    p[0] = static_cast<std::uint8_t>(r);
    p[1] = static_cast<std::uint8_t>(g);
    p[2] = static_cast<std::uint8_t>(b);
    p[3] = static_cast<std::uint8_t>(a);
}

} // namespace

TEST_CASE("phase 1 effects are registered", "[effects][phase1]")
{
    for (const char* t : {et::kChromaKey, et::kLumaKey, et::kToneCurve, et::kLevels, et::kLut}) {
        INFO(t);
        REQUIRE(model::findEffectInfo(t));
        CHECK(model::findEffectInfo(t)->category == model::EffectCategory::Color);
        CHECK(model::validateEffectInfo(*model::findEffectInfo(t)).empty());
    }
    for (const char* t : {et::kMask, et::kDisplacement}) {
        INFO(t);
        REQUIRE(model::findEffectInfo(t));
        CHECK(model::findEffectInfo(t)->category == model::EffectCategory::Transform);
    }
    CHECK(model::findEffectInfo(et::kMask)->param("center")->previewHandle);
    CHECK(model::findEffectInfo(et::kToneCurve)->param("master")->ui == model::ParamUi::Curve);
    CHECK(model::findEffectInfo(et::kLut)->param("file")->ui == model::ParamUi::File);
}

TEST_CASE("chroma key and luma key", "[effects][phase1]")
{
    RgbaImage img = solid(4, 1, 0, 177, 64); // the default key green
    put(img, 1, 0, 220, 30, 30);             // red
    put(img, 2, 0, 128, 128, 128);           // grey
    put(img, 3, 0, 200, 230, 180);           // pale, greenish (spill)
    const EffectedImage k = run(img, fx(et::kChromaKey));
    CHECK(k.image.pixel(0, 0)[3] == 0);
    CHECK(k.image.pixel(1, 0)[3] == 255);
    CHECK(k.image.pixel(2, 0)[3] == 255); // greys are never keyed
    CHECK(k.image.pixel(3, 0)[1] < 230);  // green spill reduced
    CHECK(k.image.pixel(1, 0)[0] == 220); // other colours untouched (red has no green component to remove)
    const EffectedImage inv = run(img, fx(et::kChromaKey, {{"invert", 1}}));
    CHECK(inv.image.pixel(0, 0)[3] == 255);
    CHECK(inv.image.pixel(1, 0)[3] == 0);
    const EffectedImage view = run(img, fx(et::kChromaKey, {{"view", 1}, {"spill", 0}}));
    CHECK(view.image.pixel(0, 0)[0] == 0);
    CHECK(view.image.pixel(1, 0)[0] == 255);
    CHECK(view.image.pixel(0, 0)[3] == 255);
    // Wider tolerance keys nearby greens too.
    RgbaImage near = solid(1, 1, 40, 160, 90);
    CHECK(run(near, fx(et::kChromaKey, {{"tolerance", 5}, {"softness", 0}})).image.pixel(0, 0)[3] == 255);
    CHECK(run(near, fx(et::kChromaKey, {{"tolerance", 60}})).image.pixel(0, 0)[3] == 0);

    RgbaImage grey = solid(3, 1, 10, 10, 10);
    put(grey, 1, 0, 128, 128, 128);
    put(grey, 2, 0, 250, 250, 250);
    const EffectedImage dark = run(grey, fx(et::kLumaKey, {{"mode", 0}, {"softness", 10}}));
    CHECK(dark.image.pixel(0, 0)[3] == 0);
    CHECK(dark.image.pixel(1, 0)[3] > 100); // around the level: half
    CHECK(dark.image.pixel(2, 0)[3] == 255);
    const EffectedImage bright = run(grey, fx(et::kLumaKey, {{"mode", 1}, {"softness", 10}}));
    CHECK(bright.image.pixel(0, 0)[3] == 255);
    CHECK(bright.image.pixel(2, 0)[3] == 0);
    const EffectedImage gradual = run(grey, fx(et::kLumaKey, {{"mode", 2}, {"level", 255}}));
    CHECK(gradual.image.pixel(0, 0)[3] < gradual.image.pixel(1, 0)[3]);
    CHECK(gradual.image.pixel(1, 0)[3] < gradual.image.pixel(2, 0)[3]);
}

TEST_CASE("mask: shapes, feather, invert, centre", "[effects][phase1]")
{
    const RgbaImage img = solid(200, 200, 255, 255, 255);
    auto alpha = [](const EffectedImage& e, int x, int y) { return static_cast<int>(e.image.pixel(x, y)[3]); };
    const EffectedImage circle = run(img, fx(et::kMask, {{"shape", 1}, {"width", 100}, {"height", 100}}));
    CHECK(alpha(circle, 100, 100) == 255);
    CHECK(alpha(circle, 100, 52) == 255); // just inside the radius 50
    CHECK(alpha(circle, 100, 48) == 0);
    CHECK(alpha(circle, 140, 140) == 0); // inside the square, outside the circle
    const EffectedImage square = run(img, fx(et::kMask, {{"shape", 0}, {"width", 100}, {"height", 100}}));
    CHECK(alpha(square, 140, 140) == 255);
    CHECK(alpha(square, 160, 100) == 0);
    const EffectedImage turned = run(img, fx(et::kMask, {{"shape", 0}, {"width", 100}, {"height", 100}, {"rotation", 45}}));
    CHECK(alpha(turned, 140, 140) == 0); // the corner turned away
    CHECK(alpha(turned, 165, 100) == 255);
    const EffectedImage inv = run(img, fx(et::kMask, {{"shape", 1}, {"width", 100}, {"height", 100}, {"invert", 1}}));
    CHECK(alpha(inv, 100, 100) == 0);
    CHECK(alpha(inv, 5, 5) == 255);
    const EffectedImage soft = run(img, fx(et::kMask, {{"shape", 1}, {"width", 100}, {"height", 100}, {"feather", 40}}));
    CHECK(alpha(soft, 100, 50) > 50); // around the edge: in between
    CHECK(alpha(soft, 100, 50) < 220);
    const EffectedImage moved = run(img, fx(et::kMask, {{"shape", 1}, {"width", 40}, {"height", 40}, {"center.x", 60}}));
    CHECK(alpha(moved, 160, 100) == 255);
    CHECK(alpha(moved, 100, 100) == 0);
    // The object scale: the shape follows it (object pixels).
    EffectContext half;
    half.scaleX = half.scaleY = 0.5;
    const EffectedImage scaled = run(img, fx(et::kMask, {{"shape", 1}, {"width", 100}, {"height", 100}}), half);
    CHECK(alpha(scaled, 100, 77) == 255); // radius 25 at half scale
    CHECK(alpha(scaled, 100, 73) == 0);
    for (int shape : {2, 3, 4, 5, 6}) {
        INFO(shape);
        const EffectedImage s = run(img, fx(et::kMask, {{"shape", shape}, {"width", 150}, {"height", 150}}));
        CHECK(alpha(s, 100, 100) == 255);
        CHECK(alpha(s, 2, 2) == 0);
    }
}

TEST_CASE("displacement map", "[effects][phase1]")
{
    RgbaImage img(64, 64);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            put(img, x, y, (x / 8) % 2 ? 255 : 0, 0, 0);
        }
    }
    CHECK(findVideoProcessor(et::kDisplacement)->isIdentity(fx(et::kDisplacement, {{"amountX", 0}, {"amountY", 0}})));
    for (int map = 0; map < 6; ++map) {
        INFO(map);
        const EffectedImage d = run(img, fx(et::kDisplacement, {{"map", map}, {"amountX", 6}, {"amountY", 6}, {"size", 20}}));
        CHECK(d.image.width == 64 + 12); // grown so nothing is cut
        CHECK(d.image.height == 64 + 12);
        // Something moved (the stripes are not where they were).
        int differ = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                differ += d.image.pixel(x + 6, y + 6)[0] != img.pixel(x, y)[0] ? 1 : 0;
            }
        }
        if (map != 2) { // vertical waves do not change vertical stripes
            CHECK(differ > 50);
        }
    }
    // Moves over time.
    EffectContext t1, t2;
    t2.localSeconds = 1.0;
    const Effect e = fx(et::kDisplacement, {{"map", 1}, {"amountX", 6}});
    CHECK(run(img, e, t1).image.pixels != run(img, e, t2).image.pixels);
}

TEST_CASE("tone curve, levels", "[effects][phase1]")
{
    // Curves: parsing, formatting, the table.
    CHECK(model::parseCurvePoints("0,0 255,255").size() == 2);
    CHECK(model::parseCurvePoints("junk").size() == 2); // identity
    const auto pts = model::parseCurvePoints("255,255 0,0 128,200 128,10 x,5");
    REQUIRE(pts.size() == 3); // sorted, the second point at the same x and the bad pair dropped
    CHECK(pts[1].first == 128.0);
    CHECK(model::formatCurvePoints(pts) == "0,0 128,10 255,255");
    const auto table = model::curveTable(model::parseCurvePoints("0,0 64,128 255,255"));
    CHECK(table[64] == Approx(128));
    for (int i = 1; i < 256; ++i) {
        CHECK(table[static_cast<std::size_t>(i)] >= table[static_cast<std::size_t>(i - 1)]); // monotone, no overshoot
        CHECK(table[static_cast<std::size_t>(i)] <= 255.0);
    }

    RgbaImage img = solid(3, 1, 0, 0, 0);
    put(img, 1, 0, 100, 150, 200);
    put(img, 2, 0, 255, 255, 255);
    Effect identityCurve = fx(et::kToneCurve);
    CHECK(findVideoProcessor(et::kToneCurve)->isIdentity(identityCurve));
    Effect negative = fx(et::kToneCurve);
    negative.text["master"] = "0,255 255,0";
    const EffectedImage n = run(img, negative);
    CHECK(n.image.pixel(0, 0)[0] == 255);
    CHECK(n.image.pixel(1, 0)[1] == 105);
    Effect redOnly = fx(et::kToneCurve);
    redOnly.text["red"] = "0,0 255,128";
    const EffectedImage r = run(img, redOnly);
    CHECK(r.image.pixel(2, 0)[0] == 128);
    CHECK(r.image.pixel(2, 0)[1] == 255);

    const EffectedImage lv = run(img, fx(et::kLevels, {{"inBlack", 50}, {"inWhite", 150}}));
    CHECK(lv.image.pixel(1, 0)[0] == 128); // (100-50)/100
    CHECK(lv.image.pixel(1, 0)[1] == 255);
    CHECK(lv.image.pixel(1, 0)[2] == 255);
    const EffectedImage gamma = run(img, fx(et::kLevels, {{"gamma", 2.0}}));
    CHECK(gamma.image.pixel(1, 0)[0] > 100);
    const EffectedImage out = run(img, fx(et::kLevels, {{"outBlack", 20}, {"outWhite", 200}}));
    CHECK(out.image.pixel(0, 0)[0] == 20);
    CHECK(out.image.pixel(2, 0)[0] == 200);
    const EffectedImage blue = run(img, fx(et::kLevels, {{"channel", 3}, {"outWhite", 100}}));
    CHECK(blue.image.pixel(2, 0)[0] == 255);
    CHECK(blue.image.pixel(2, 0)[2] == 100);
    CHECK(findVideoProcessor(et::kLevels)->isIdentity(fx(et::kLevels)));
}

TEST_CASE("LUT (.cube)", "[effects][phase1]")
{
    // 2x2x2 inverting LUT (red fastest).
    const std::string invert = "TITLE \"inv\"\n# comment\nLUT_3D_SIZE 2\n"
                               "1 1 1\n0 1 1\n1 0 1\n0 0 1\n1 1 0\n0 1 0\n1 0 0\n0 0 0\n";
    auto o = builtin::cubeLookupForTest(invert, 0.25, 0.5, 1.0);
    REQUIRE(o);
    CHECK((*o)[0] == Approx(0.75));
    CHECK((*o)[1] == Approx(0.5));
    CHECK((*o)[2] == Approx(0.0));
    const std::string oneD = "LUT_1D_SIZE 3\n0 0 0\n0.25 0.5 1\n1 1 1\n";
    o = builtin::cubeLookupForTest(oneD, 0.5, 0.5, 0.5);
    REQUIRE(o);
    CHECK((*o)[0] == Approx(0.25));
    CHECK((*o)[2] == Approx(1.0));
    CHECK_FALSE(builtin::cubeLookupForTest("LUT_3D_SIZE 3\n0 0 0\n", 0, 0, 0)); // too few entries
    // Through the effect, from a file.
    const auto file = std::filesystem::temp_directory_path() / "destiny_test_invert.cube";
    {
        std::ofstream f(file);
        f << invert;
    }
    Effect lut = fx(et::kLut);
    CHECK(findVideoProcessor(et::kLut)->isIdentity(lut)); // no file
    lut.text["file"] = file.string();
    const RgbaImage img = solid(1, 1, 255, 0, 64);
    const EffectedImage applied = run(img, lut);
    CHECK(applied.image.pixel(0, 0)[0] == 0);
    CHECK(applied.image.pixel(0, 0)[1] == 255);
    CHECK(applied.image.pixel(0, 0)[2] == 191);
    lut.params["strength"] = 50;
    CHECK(run(img, lut).image.pixel(0, 0)[0] == 128);
    lut.text["file"] = (std::filesystem::temp_directory_path() / "destiny_no_such.cube").string();
    CHECK(run(img, lut).image.pixels == img.pixels); // unreadable: unchanged
    std::filesystem::remove(file);
}

TEST_CASE("track matte compositing", "[effects][phase1]")
{
    RgbaImage picture = solid(3, 1, 200, 100, 50); // premultiplied, opaque
    RgbaImage matte(3, 1, 0, 0, 0, 0);
    put(matte, 0, 0, 255, 255, 255, 255); // opaque white
    put(matte, 1, 0, 0, 0, 0, 255);       // opaque black
    // pixel 2: transparent
    RgbaImage a = picture;
    applyTrackMatte(a, matte, model::TrackMatte::Alpha);
    CHECK(a.pixel(0, 0)[3] == 255);
    CHECK(a.pixel(1, 0)[3] == 255);
    CHECK(a.pixel(2, 0)[3] == 0);
    CHECK(a.pixel(2, 0)[0] == 0); // premultiplied: colour too
    RgbaImage ai = picture;
    applyTrackMatte(ai, matte, model::TrackMatte::AlphaInverted);
    CHECK(ai.pixel(0, 0)[3] == 0);
    CHECK(ai.pixel(2, 0)[3] == 255);
    RgbaImage l = picture;
    applyTrackMatte(l, matte, model::TrackMatte::Luma);
    CHECK(l.pixel(0, 0)[3] == 255);
    CHECK(l.pixel(1, 0)[3] == 0);
    CHECK(l.pixel(2, 0)[3] == 0);
    RgbaImage li = picture;
    applyTrackMatte(li, matte, model::TrackMatte::LumaInverted);
    CHECK(li.pixel(0, 0)[3] == 0);
    CHECK(li.pixel(1, 0)[3] == 255);
    CHECK(li.pixel(2, 0)[3] == 255);
    RgbaImage none = picture;
    applyTrackMatte(none, matte, model::TrackMatte::None);
    CHECK(none.pixels == picture.pixels);
}
