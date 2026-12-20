// Effect phase 3: blur effects (ぼかし・放射ブラー・モーションブラー・レンズブラー・方向ブラー・シャープ・凸エッジ).

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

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

int alphaAt(const EffectedImage& img, int x, int y)
{
    return img.image.pixel(x, y)[3];
}

int redAt(const EffectedImage& img, int x, int y)
{
    return img.image.pixel(x, y)[0];
}

/// Transparent canvas with one white opaque pixel in the middle.
RgbaImage dot(int w, int h)
{
    RgbaImage img(w, h, 0, 0, 0, 0);
    std::uint8_t* p = img.pixel(w / 2, h / 2);
    p[0] = p[1] = p[2] = p[3] = 255;
    return img;
}

/// Opaque vertical stripes (constant along y), 4 px wide.
RgbaImage stripes(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = (x / 4) % 2 ? 255 : 0;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = v;
        }
    }
    return img;
}

/// Opaque: dark left half, bright right half.
RgbaImage step(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = x < w / 2 ? 40 : 200;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = v;
        }
    }
    return img;
}

bool identity(const Effect& e)
{
    return findVideoProcessor(e.type)->isIdentity(e);
}

/// Mean absolute difference of the red channel between neighbouring pixels along a row / column.
double rowContrast(const EffectedImage& img, int y, int x0, int x1)
{
    double s = 0;
    for (int x = x0; x < x1; ++x) {
        s += std::abs(redAt(img, x + 1, y) - redAt(img, x, y));
    }
    return s / (x1 - x0);
}

} // namespace

TEST_CASE("blur effects are registered in their category with descriptions", "[effects][blur-effects]")
{
    for (const char* t : {et::kBlur, et::kRadialBlur, et::kMotionBlur, et::kLensBlur, et::kDirectionalBlur,
                          et::kSharpen, et::kEdge}) {
        INFO(t);
        const model::EffectInfo* info = model::findEffectInfo(t);
        REQUIRE(info);
        CHECK(info->category == model::EffectCategory::Blur);
        CHECK_FALSE(info->description.empty());
        CHECK(model::validateEffectInfo(*info).empty());
        // Fully transparent input stays fully transparent.
        const EffectedImage out = run(RgbaImage(5, 4, 0, 0, 0, 0), model::makeEffect(*info));
        for (std::size_t i = 3; i < out.image.pixels.size(); i += 4) {
            CHECK(out.image.pixels[i] == 0);
        }
        CHECK(out.offsetX == 0.0);
        CHECK(out.offsetY == 0.0);
    }
    // Only the radial blur centre is a preview handle.
    CHECK(model::findEffectInfo(et::kRadialBlur)->param("center")->previewHandle);
    CHECK_FALSE(model::findEffectInfo(et::kDirectionalBlur)->param("vector")->previewHandle);
}

TEST_CASE("blur: X/Y amounts, quality, old projects unchanged", "[effects][blur-effects]")
{
    // A project from 0.12 has only radius and fixedSize: the new values are neutral.
    Effect old = fx(et::kBlur, {{"radius", 12}});
    Effect loaded = old;
    for (const char* k : {"horizontal", "vertical", "quality"}) {
        loaded.params.erase(k);
    }
    model::normalizeEffect(loaded);
    CHECK(loaded == old);
    RgbaImage expected = dot(31, 21);
    blurImage(expected, 12, 12, true);
    CHECK(run(dot(31, 21), loaded).image.pixels == expected.pixels);

    // Horizontal only: no vertical spread.
    const EffectedImage h = run(dot(31, 21), fx(et::kBlur, {{"radius", 8}, {"vertical", 0}}));
    CHECK(h.image.height == 21);
    CHECK(h.image.width > 31);
    CHECK(alphaAt(h, h.image.width / 2 + 3, 10) > 0);
    CHECK(alphaAt(h, h.image.width / 2, 9) == 0);
    // Quality: one box pass is flat-topped, five passes are smoother; all keep the total.
    auto total = [](const EffectedImage& img) {
        double s = 0;
        for (std::size_t i = 3; i < img.image.pixels.size(); i += 4) {
            s += img.image.pixels[i];
        }
        return s;
    };
    const RgbaImage square(10, 10, 255, 255, 255, 255);
    for (int q : {0, 1, 2}) {
        INFO(q);
        const EffectedImage b = run(square, fx(et::kBlur, {{"radius", 6}, {"quality", q}}));
        CHECK(std::abs(total(b) - 100.0 * 255.0) < 100.0 * 255.0 * 0.04);
    }
    CHECK(run(square, fx(et::kBlur, {{"radius", 6}, {"quality", 0}})).image.pixels !=
          run(square, fx(et::kBlur, {{"radius", 6}, {"quality", 2}})).image.pixels);
    CHECK(identity(fx(et::kBlur, {{"radius", 0}, {"fixedSize", 1}})));
}

TEST_CASE("radial blur: blurs along the rays from the centre", "[effects][blur-effects]")
{
    // Vertical stripes, centre in the middle: along the middle row the rays
    // run across the stripes (blurred); along the middle column they run
    // along them (unchanged).
    const RgbaImage src = stripes(81, 81);
    const EffectedImage out = run(src, fx(et::kRadialBlur, {{"strength", 40}}));
    REQUIRE(out.image.width == 81); // the size is kept
    CHECK(rowContrast(out, 40, 60, 78) < rowContrast(EffectedImage{src, 0, 0, {}}, 40, 60, 78) * 0.5);
    for (int y : {2, 20, 60, 78}) {
        CHECK(redAt(out, 41, y) == src.pixel(41, y)[0]);
    }
    // The centre pixel itself does not move.
    CHECK(redAt(out, 40, 40) == src.pixel(40, 40)[0]);

    // Blur range: inside it, the picture stays sharp.
    const EffectedImage ranged = run(src, fx(et::kRadialBlur, {{"strength", 40}, {"range", 60}}));
    CHECK(rowContrast(ranged, 40, 42, 50) > rowContrast(out, 40, 42, 50));

    // Moving the centre (object pixels, times the object scale) moves the sharp column.
    EffectContext ctx;
    ctx.scaleX = ctx.scaleY = 2.0;
    const EffectedImage moved = run(src, fx(et::kRadialBlur, {{"strength", 40}, {"center.x", -10}}), ctx); // -20 px
    for (int y : {5, 75}) {
        CHECK(redAt(moved, 21, y) == src.pixel(21, y)[0]);
    }
    // Direction and quality change the result; strength 0 and mix 100 % do nothing.
    CHECK(run(src, fx(et::kRadialBlur, {{"direction", 1}})).image.pixels != out.image.pixels);
    CHECK(run(src, fx(et::kRadialBlur, {{"strength", 40}, {"quality", 2}})).image.pixels != out.image.pixels);
    CHECK(identity(fx(et::kRadialBlur, {{"strength", 0}})));
    CHECK(identity(fx(et::kRadialBlur, {{"mix", 100}})));
    const EffectedImage halfMix = run(src, fx(et::kRadialBlur, {{"strength", 40}, {"mix", 50}}));
    CHECK(std::abs(redAt(halfMix, 70, 40) - (redAt(out, 70, 40) + src.pixel(70, 40)[0]) / 2) <= 1);
}

TEST_CASE("motion blur and directional blur: smear along a direction, growing the image", "[effects][blur-effects]")
{
    const EffectedImage both = run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}}));
    REQUIRE(both.image.width == 9 + 2 * 5); // half the length on each side
    CHECK(both.image.height == 9);
    const int cx = both.image.width / 2;
    CHECK(alphaAt(both, cx - 4, 4) > 0);
    CHECK(alphaAt(both, cx + 4, 4) > 0);
    CHECK(alphaAt(both, cx, 3) == 0); // nothing vertical
    CHECK(alphaAt(both, cx, 5) == 0);

    // Forward: the trail goes to +x (angle 0) only.
    const EffectedImage fwd = run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}, {"direction", 1}}));
    REQUIRE(fwd.image.width == 9 + 2 * 10);
    const int fc = fwd.image.width / 2;
    CHECK(alphaAt(fwd, fc + 6, 4) > 0);
    CHECK(alphaAt(fwd, fc - 3, 4) == 0);
    const EffectedImage back = run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}, {"direction", 2}}));
    CHECK(alphaAt(back, fc - 6, 4) > 0);
    CHECK(alphaAt(back, fc + 3, 4) == 0);

    // 90° = downwards; the same as a directional blur of (0, 10).
    const EffectedImage down = run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}, {"angle", 90}}));
    CHECK(down.image.width == 9);
    CHECK(down.image.height == 19);
    const EffectedImage vec = run(dot(9, 9), fx(et::kDirectionalBlur, {{"vector.x", 0}, {"vector.y", 10}}));
    CHECK(vec.image.pixels == down.image.pixels);
    // Strength scales the vector; object scale too.
    CHECK(run(dot(9, 9), fx(et::kDirectionalBlur, {{"strength", 50}})).image.width == 9 + 2 * 5);
    EffectContext ctx;
    ctx.scaleX = 2.0;
    CHECK(run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}}), ctx).image.width == 9 + 2 * 10);
    // The total amount of colour is kept (it is only spread out).
    double sum = 0;
    for (std::size_t i = 3; i < both.image.pixels.size(); i += 4) {
        sum += both.image.pixels[i];
    }
    CHECK(std::abs(sum - 255.0) < 20.0);
    CHECK(identity(fx(et::kMotionBlur, {{"length", 0}})));
    CHECK(identity(fx(et::kDirectionalBlur, {{"vector.x", 0}, {"vector.y", 0}})));
    // Mix with the original (grown to the same size); 100 % is the original.
    const EffectedImage mixed = run(dot(9, 9), fx(et::kMotionBlur, {{"length", 10}, {"mix", 50}}));
    REQUIRE(mixed.image.width == both.image.width);
    CHECK(std::abs(alphaAt(mixed, cx, 4) - (255 + alphaAt(both, cx, 4)) / 2) <= 1);
    CHECK(std::abs(alphaAt(mixed, cx + 3, 4) - alphaAt(both, cx + 3, 4) / 2) <= 1);
    CHECK(identity(fx(et::kMotionBlur, {{"mix", 100}})));
}

TEST_CASE("lens blur: round bokeh, highlights, edges", "[effects][blur-effects]")
{
    const EffectedImage out = run(dot(21, 21), fx(et::kLensBlur, {{"radius", 6}, {"strength", 0}}));
    REQUIRE(out.image.width == 21 + 2 * 6);
    const int c = out.image.width / 2;
    // A disc: inside the radius there is something, outside nothing.
    CHECK(alphaAt(out, c + 4, c) > 0);
    CHECK(alphaAt(out, c, c - 4) > 0);
    CHECK(alphaAt(out, c + 3, c + 3) > 0);  // diagonal, 4.2 px
    CHECK(alphaAt(out, c + 6, c + 6) == 0); // diagonal, 8.5 px
    CHECK(alphaAt(out, c + 8, c) == 0);
    // Fixed size keeps the size.
    CHECK(run(dot(21, 21), fx(et::kLensBlur, {{"fixedSize", 1}})).image.width == 21);

    // Highlights: one bright pixel among dark ones blooms brighter with strength.
    RgbaImage scene(21, 21, 20, 20, 20, 255);
    std::uint8_t* hot = scene.pixel(10, 10);
    hot[0] = hot[1] = hot[2] = 255;
    const Effect plain = fx(et::kLensBlur, {{"radius", 5}, {"strength", 0}, {"fixedSize", 1}});
    const Effect bloom = fx(et::kLensBlur, {{"radius", 5}, {"strength", 100}, {"fixedSize", 1}});
    CHECK(redAt(run(scene, bloom), 12, 10) > redAt(run(scene, plain), 12, 10) + 12); // ~44 vs ~23 in theory
    CHECK(redAt(run(scene, bloom), 14, 10) > redAt(run(scene, plain), 14, 10) + 12); // the whole disc, not a dot
    CHECK(identity(fx(et::kLensBlur, {{"radius", 0}, {"fixedSize", 1}})));
}

TEST_CASE("sharpen: threshold keeps soft areas; old projects unchanged", "[effects][blur-effects]")
{
    // Gentle ramp (small differences) + a hard edge.
    RgbaImage img(40, 3);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 40; ++x) {
            const int v = x < 20 ? 100 + x : (x < 30 ? 120 : 230);
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = static_cast<std::uint8_t>(v);
        }
    }
    const EffectedImage none = run(img, fx(et::kSharpen, {{"amount", 300}}));
    const EffectedImage thr = run(img, fx(et::kSharpen, {{"amount", 300}, {"threshold", 10}}));
    CHECK(redAt(thr, 10, 1) == img.pixel(10, 1)[0]); // soft ramp kept
    CHECK(redAt(thr, 29, 1) == redAt(none, 29, 1));   // the hard edge still sharpened
    CHECK(redAt(thr, 29, 1) < 120);

    Effect old = fx(et::kSharpen, {{"amount", 200}});
    old.params.erase("threshold");
    model::normalizeEffect(old);
    RgbaImage expected = img;
    sharpenImage(expected, 2.0, 2.0, 2.0);
    CHECK(run(img, old).image.pixels == expected.pixels);
    CHECK(identity(fx(et::kSharpen, {{"amount", 0}})));
}

TEST_CASE("emboss: raised edge, outline, emphasis", "[effects][blur-effects]")
{
    const RgbaImage src = step(40, 9);
    // Outline only: black where flat, a bright line at the step.
    const EffectedImage outline = run(src, fx(et::kEdge, {{"mode", 1}, {"threshold", 0}}));
    CHECK(redAt(outline, 5, 4) == 0);
    CHECK(redAt(outline, 35, 4) == 0);
    CHECK(redAt(outline, 20, 4) > 60);
    // Emphasis: the picture with a darker line at the step.
    const EffectedImage emph = run(src, fx(et::kEdge, {{"mode", 2}, {"threshold", 0}}));
    CHECK(redAt(emph, 5, 4) == 40);
    CHECK(redAt(emph, 20, 4) < 200 - 60);
    // Raised: light from the left (180°) brightens the slope facing left...
    // The step rises to the right, so its slope faces left: brighter.
    const EffectedImage lit = run(src, fx(et::kEdge, {{"angle", 180}, {"threshold", 0}}));
    CHECK(redAt(lit, 20, 4) > 200);
    const EffectedImage shadow = run(src, fx(et::kEdge, {{"angle", 0}, {"threshold", 0}}));
    CHECK(redAt(shadow, 20, 4) < 150);
    // Threshold hides weak edges.
    CHECK(run(src, fx(et::kEdge, {{"mode", 1}, {"threshold", 100}})).image.pixels[sizeof(std::uint8_t) * 0] == 0);
    CHECK(identity(fx(et::kEdge, {{"strength", 0}})));
    // Alpha is kept.
    CHECK(alphaAt(lit, 20, 4) == 255);
}

TEST_CASE("blur effects give the same pixels with any number of threads", "[effects][blur-effects]")
{
    RgbaImage src(160, 90);
    for (int y = 0; y < 90; ++y) {
        for (int x = 0; x < 160; ++x) {
            std::uint8_t* p = src.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 255 / 159);
            p[1] = static_cast<std::uint8_t>(y * 255 / 89);
            p[2] = static_cast<std::uint8_t>((x * 7 + y * 13) % 256);
            p[3] = static_cast<std::uint8_t>(x < 10 ? 0 : 255);
        }
    }
    const std::vector<Effect> chain = {
        fx(et::kBlur, {{"radius", 4}, {"vertical", 50}}), fx(et::kRadialBlur), fx(et::kMotionBlur),
        fx(et::kLensBlur, {{"radius", 3}}),              fx(et::kDirectionalBlur), fx(et::kSharpen, {{"threshold", 5}}),
        fx(et::kEdge),
    };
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
