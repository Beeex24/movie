// 追加開発 Phase 2: コーナーピン, メッシュワープ, ベジェワープ, タービュレントディスプレイス,
// レンズフレア, ブルーム, 色収差, フラクタルノイズ.

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Effects.h"

#include "../../src/render/src/effects/BuiltinEffects.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>

using namespace destiny;
using namespace destiny::render;
using model::Effect;
using Catch::Approx;
namespace et = model::effect_type;
using builtin::padImage;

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

void fill(RgbaImage& img, int x0, int y0, int x1, int y1, int r, int g, int b, int a = 255)
{
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(r);
            p[1] = static_cast<std::uint8_t>(g);
            p[2] = static_cast<std::uint8_t>(b);
            p[3] = static_cast<std::uint8_t>(a);
        }
    }
}

RgbaImage checker(int w, int h, int cell)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = ((x / cell + y / cell) % 2) ? 230 : 20;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = v;
            p[1] = v;
            p[2] = v;
            p[3] = 255;
        }
    }
    return img;
}

int diffCount(const RgbaImage& a, const RgbaImage& b)
{
    if (a.width != b.width || a.height != b.height) {
        return -1;
    }
    int n = 0;
    for (std::size_t i = 0; i < a.pixels.size(); ++i) {
        n += std::abs(int(a.pixels[i]) - int(b.pixels[i])) > 8 ? 1 : 0;
    }
    return n;
}

} // namespace

TEST_CASE("phase 2 effects are registered", "[effects][roadmap2]")
{
    registerBuiltinEffects();
    for (const char* t : {et::kCornerPin, et::kMeshWarp, et::kBezierWarp, et::kTurbulentDisplace, et::kLensFlare,
                          et::kBloom, et::kChromaticAberration, et::kFractalNoise}) {
        INFO(t);
        REQUIRE(model::findEffectInfo(t));
        CHECK(findVideoProcessor(t));
    }
    const model::EffectInfo* pin = model::findEffectInfo(et::kCornerPin);
    const model::EffectParamInfo* br = pin->param("bottomRight");
    REQUIRE(br);
    CHECK(br->previewHandle);
    CHECK(br->handleOrigin == model::EffectParamInfo::HandleOrigin::EffectInput);
    CHECK(br->handleFractionX == 0.5);
    CHECK(br->handleFractionY == 0.5);
    CHECK(model::findEffectInfo(et::kMeshWarp)->params.size() == 16);
    CHECK(model::findEffectInfo(et::kBezierWarp)->params.size() == 12);
    // Defaults change nothing for the warps (the processor is skipped).
    const RgbaImage img = checker(40, 30, 5);
    for (const char* t : {et::kCornerPin, et::kMeshWarp, et::kBezierWarp}) {
        const EffectedImage out = run(img, fx(t));
        CHECK(out.image.pixels == img.pixels);
        REQUIRE(out.stages.size() == 1); // the input is recorded for the preview handles
        CHECK(out.stages[0].width == 40);
        CHECK(out.stages[0].height == 30);
    }
}

TEST_CASE("corner pin", "[effects][roadmap2]")
{
    const RgbaImage img = solid(100, 80, 200, 40, 40);
    // Pull the top corners inwards: a trapezoid, same bounds (plus the soft edge).
    EffectedImage out = run(img, fx(et::kCornerPin, {{"topLeft.x", 30}, {"topRight.x", -30}}));
    CHECK(out.image.width == 102);
    CHECK(out.image.height == 82);
    CHECK(out.offsetX == Approx(0.0));
    CHECK(out.image.pixel(5, 3)[3] == 0);      // cut away at the top left
    CHECK(out.image.pixel(51, 3)[3] == 255);   // the top centre stays
    CHECK(out.image.pixel(3, 78)[3] == 255);   // the bottom is untouched
    CHECK(out.image.pixel(51, 40)[0] == 200);
    // Straight edge between (30, 0) and (0, 80): at y = 40 it is at x = 15 (+1 margin).
    CHECK(out.image.pixel(13, 41)[3] < 60);
    CHECK(out.image.pixel(18, 41)[3] > 200);

    // A corner moved outside: the picture grows towards it and the centre follows.
    out = run(img, fx(et::kCornerPin, {{"bottomRight.x", 60}, {"bottomRight.y", 20}}));
    CHECK(out.image.width == 162);
    CHECK(out.image.height == 102);
    CHECK(out.offsetX == Approx(30.0));
    CHECK(out.offsetY == Approx(10.0));
    // Perspective: a texture keeps straight lines (the quad's diagonal of the source).
    const RgbaImage ch = checker(64, 64, 8);
    out = run(ch, fx(et::kCornerPin, {{"topLeft.x", 20}, {"topRight.x", -20}}));
    CHECK(out.image.pixel(33, 60)[3] == 255);
    CHECK(diffCount(out.image, padImage(ch, 1, 1)) > 100);
    // Degenerate quads leave the picture as it is.
    out = run(img, fx(et::kCornerPin, {{"topLeft.x", 100}, {"bottomLeft.x", 100}, {"bottomLeft.y", -80}}));
    CHECK(out.image.width > 0);
}

TEST_CASE("mesh warp and bezier warp", "[effects][roadmap2]")
{
    RgbaImage img = solid(90, 90, 220, 30, 30);
    fill(img, 45, 0, 90, 90, 30, 30, 220); // left red, right blue
    // Move the two inner columns of the middle rows to the right.
    Effect mesh = fx(et::kMeshWarp, {{"p11.x", 20}, {"p12.x", 20}, {"p21.x", 20}, {"p22.x", 20}});
    EffectedImage out = run(img, mesh);
    REQUIRE(out.image.width >= 90);
    const int ox = (out.image.width - 90) / 2;
    const int oy = (out.image.height - 90) / 2;
    CHECK(out.image.pixel(ox + 55, oy + 45)[0] > 150); // red reaches past the old boundary
    CHECK(out.image.pixel(ox + 55, oy + 2)[2] > 150);  // but not at the fixed top edge
    CHECK(out.image.pixel(ox + 1, oy + 1)[3] > 200);   // corners stay
    // Moving every vertex by the same amount moves the whole picture.
    Effect all = fx(et::kMeshWarp);
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            all.params["p" + std::to_string(r) + std::to_string(c) + ".y"] = 10;
        }
    }
    out = run(img, all);
    CHECK(out.offsetY == Approx(10.0).margin(1.0));
    CHECK(out.image.height <= 94);

    // Bezier: the top tangents pulled up make the top edge bulge.
    Effect bez = fx(et::kBezierWarp, {{"topLeftTangent.y", -40}, {"topRightTangent.y", -40}});
    out = run(img, bez);
    CHECK(out.image.height >= 118); // 3/4 of 40 = 30 above the old top
    CHECK(out.offsetY < -10);
    CHECK(out.image.pixel(out.image.width / 2, 5)[3] > 200);  // filled up to the bulge
    CHECK(out.image.pixel(3, 5)[3] == 0);                     // the corners did not move
    // Corners of the bezier warp behave like a corner pin.
    out = run(img, fx(et::kBezierWarp, {{"bottomRight.x", 30}}));
    CHECK(out.image.width >= 120);
}

TEST_CASE("turbulent displace", "[effects][roadmap2]")
{
    const RgbaImage img = checker(120, 90, 10);
    const Effect e = fx(et::kTurbulentDisplace, {{"amount", 12}, {"size", 40}, {"pin", 0}});
    const EffectedImage a = run(img, e);
    const EffectedImage b = run(img, e);
    CHECK(a.image.pixels == b.image.pixels); // the same frame always looks the same
    CHECK(a.image.width == 120 + 24);
    CHECK(diffCount(a.image, padImage(img, 12, 12)) > 500);
    // Evolution changes the pattern; every type moves pixels.
    Effect evolved = e;
    evolved.params["evolution"] = 90;
    CHECK(diffCount(run(img, evolved).image, a.image) > 300);
    for (int type = 1; type <= 5; ++type) {
        Effect t = e;
        t.params["type"] = type;
        INFO(type);
        CHECK(diffCount(run(img, t).image, padImage(img, 12, 12)) > 200);
    }
    // Evolution speed animates over time.
    Effect moving = e;
    moving.params["evolutionSpeed"] = 180;
    EffectContext later;
    later.localSeconds = 0.5;
    CHECK(diffCount(run(img, moving, later).image, a.image) > 300);
    // Pinned edges: the size is kept and the border does not move.
    Effect pinned = e;
    pinned.params["pin"] = 1;
    const EffectedImage p = run(img, pinned);
    REQUIRE(p.image.width == 120);
    for (int x = 0; x < 120; x += 7) {
        CHECK(p.image.pixel(x, 0)[0] == img.pixel(x, 0)[0]);
        CHECK(p.image.pixel(x, 89)[0] == img.pixel(x, 89)[0]);
    }
    CHECK(diffCount(p.image, img) > 200);
}

TEST_CASE("lens flare, bloom", "[effects][roadmap2]")
{
    const RgbaImage black = solid(320, 180, 0, 0, 0);
    // Flare at (-100, -50) from the centre = pixel (60, 40).
    const EffectedImage f = run(black, fx(et::kLensFlare, {{"center.x", -100}, {"center.y", -50}}));
    REQUIRE(f.image.width == 320);
    CHECK(f.image.pixel(60, 40)[0] > 240);
    CHECK(f.image.pixel(300, 10)[0] < 40);
    // Ghosts lie on the line through the centre, past it.
    int ghost = 0;
    for (double t = 1.1; t <= 1.6; t += 0.05) {
        const int gx = static_cast<int>(60 + 100 * t), gy = static_cast<int>(40 + 50 * t);
        ghost = std::max(ghost, int(f.image.pixel(gx, gy)[1]));
    }
    CHECK(ghost > 15);
    for (int kind : {1, 2}) {
        const EffectedImage k = run(black, fx(et::kLensFlare, {{"center.x", -100}, {"center.y", -50}, {"kind", kind}}));
        CHECK(diffCount(k.image, f.image) > 100);
    }
    // On a transparent picture the light makes its own coverage.
    const EffectedImage clear = run(solid(100, 100, 0, 0, 0, 0), fx(et::kLensFlare, {{"center.x", 0}, {"center.y", 0}}));
    CHECK(clear.image.pixel(50, 50)[3] > 240);
    CHECK(run(black, fx(et::kLensFlare, {{"brightness", 0}})).image.pixels == black.pixels);

    // Bloom: a white square on black glows outside itself; the picture grows.
    RgbaImage scene = solid(120, 120, 0, 0, 0);
    fill(scene, 50, 50, 70, 70, 255, 255, 255);
    const EffectedImage bl = run(scene, fx(et::kBloom, {{"radius", 20}}));
    REQUIRE(bl.image.width > 120);
    const int pad = (bl.image.width - 120) / 2;
    CHECK(bl.image.pixel(pad + 45, pad + 60)[0] > 10); // 5 px outside the square
    CHECK(bl.image.pixel(pad + 60, pad + 60)[0] == 255);
    CHECK(bl.image.pixel(pad + 5, pad + 5)[0] < bl.image.pixel(pad + 45, pad + 60)[0]);
    // Below the threshold nothing glows.
    RgbaImage dim = solid(60, 60, 0, 0, 0);
    fill(dim, 20, 20, 40, 40, 90, 90, 90);
    const EffectedImage d = run(dim, fx(et::kBloom, {{"radius", 10}, {"threshold", 70}, {"knee", 10}}));
    const int pd = (d.image.width - 60) / 2;
    CHECK(d.image.pixel(pd + 15, pd + 30)[0] == 0);
    CHECK(d.image.pixel(pd + 30, pd + 30)[0] == 90);
}

TEST_CASE("chromatic aberration", "[effects][roadmap2]")
{
    RgbaImage img = solid(60, 40, 0, 0, 0, 0);
    fill(img, 20, 10, 40, 30, 255, 255, 255);
    // Direction 0°: red reads from the left, blue from the right.
    const EffectedImage dir = run(img, fx(et::kChromaticAberration, {{"mode", 1}, {"amount", 4}, {"expand", 1}}));
    const int p = (dir.image.width - 60) / 2;
    const std::uint8_t* left = dir.image.pixel(p + 18, p + 20); // just left of the square
    CHECK(left[3] > 200);
    CHECK(left[2] > 200);
    CHECK(left[0] < 30);
    const std::uint8_t* right = dir.image.pixel(p + 41, p + 20);
    CHECK(right[0] > 200);
    CHECK(right[2] < 30);
    const std::uint8_t* mid = dir.image.pixel(p + 30, p + 20);
    CHECK((mid[0] == 255 && mid[1] == 255 && mid[2] == 255));
    // Radial: nothing moves at the centre, the edges split.
    const EffectedImage rad = run(img, fx(et::kChromaticAberration, {{"amount", 10}, {"expand", 1}}));
    const int q = (rad.image.width - 60) / 2;
    const std::uint8_t* c = rad.image.pixel(q + 30, q + 20);
    CHECK((c[0] == 255 && c[2] == 255));
    const std::uint8_t* edge = rad.image.pixel(q + 41, q + 20);
    CHECK(edge[0] > edge[2] + 50);
    CHECK(run(img, fx(et::kChromaticAberration, {{"amount", 0}})).image.pixels == img.pixels);
    // Keeping the size (default): an opaque frame stays opaque to its border, no coloured rim.
    const RgbaImage frame = solid(50, 30, 100, 150, 200);
    const EffectedImage kept = run(frame, fx(et::kChromaticAberration, {{"amount", 6}}));
    REQUIRE(kept.image.width == 50);
    CHECK(kept.image.pixel(0, 0)[3] == 255);
    CHECK(kept.image.pixel(49, 29)[0] == 100);
    CHECK(kept.image.pixel(49, 29)[2] == 200);
}

TEST_CASE("fractal noise", "[effects][roadmap2]")
{
    RgbaImage img = solid(96, 64, 128, 128, 128);
    fill(img, 0, 0, 10, 64, 0, 0, 0, 0); // a transparent strip
    const Effect e = fx(et::kFractalNoise, {{"size", 30}});
    const EffectedImage a = run(img, e);
    CHECK(a.image.pixels == run(img, e).image.pixels);
    CHECK(a.image.pixel(5, 5)[3] == 0); // only inside the object
    int lo = 255, hi = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 10; x < 96; ++x) {
            lo = std::min(lo, int(a.image.pixel(x, y)[0]));
            hi = std::max(hi, int(a.image.pixel(x, y)[0]));
            CHECK(a.image.pixel(x, y)[0] == a.image.pixel(x, y)[1]); // grey with the default colours
        }
    }
    CHECK(hi - lo > 80);
    // Evolution, offset, types, the seed all change it.
    for (auto [key, value] : {std::pair{"evolution", 120.0}, std::pair{"offset.x", 17.0}, std::pair{"fractalType", 1.0},
                              std::pair{"fractalType", 2.0}, std::pair{"noiseType", 0.0}, std::pair{"seed", 5.0}}) {
        Effect changed = e;
        changed.params[key] = value;
        INFO(key);
        CHECK(diffCount(run(img, changed).image, a.image) > 200);
    }
    // ブロック: flat cells of the size.
    const EffectedImage blocks = run(img, fx(et::kFractalNoise, {{"noiseType", 0}, {"complexity", 1}, {"size", 40}}));
    int same = 0;
    for (int x = 11; x < 95; ++x) {
        same += blocks.image.pixel(x, 30)[0] == blocks.image.pixel(x + 1, 30)[0] ? 1 : 0;
    }
    CHECK(same > 75);
    // Colours, the multiply blend, applying to the opacity.
    const EffectedImage tinted = run(img, fx(et::kFractalNoise, {{"colorDark", double(0xFF0000FFu)}, {"colorBright", double(0xFFFF00FFu)}}));
    CHECK(tinted.image.pixel(50, 30)[0] == 255);
    CHECK(tinted.image.pixel(50, 30)[2] == 0);
    const RgbaImage black = solid(40, 40, 0, 0, 0);
    CHECK(run(black, fx(et::kFractalNoise, {{"blend", 1}})).image.pixels == black.pixels);
    const EffectedImage alpha = run(solid(40, 40, 255, 255, 255), fx(et::kFractalNoise, {{"blend", 5}, {"size", 10}}));
    int partly = 0;
    for (int x = 0; x < 40; ++x) {
        partly += alpha.image.pixel(x, 20)[3] < 250 ? 1 : 0;
        CHECK(alpha.image.pixel(x, 20)[0] == 255);
    }
    CHECK(partly > 10);
    CHECK(run(img, fx(et::kFractalNoise, {{"opacity", 0}})).image.pixels == img.pixels);
}
