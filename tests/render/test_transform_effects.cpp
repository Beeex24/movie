// Effect phase 4: transform effects (ラスター・モザイク・クロップ・拡大縮小・回転・振動).

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/FramePlan.h"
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

bool identity(const Effect& e)
{
    return findVideoProcessor(e.type)->isIdentity(e);
}

/// Transparent image with an opaque white vertical line at column `x`.
RgbaImage vline(int w, int h, int x)
{
    RgbaImage img(w, h, 0, 0, 0, 0);
    for (int y = 0; y < h; ++y) {
        std::uint8_t* p = img.pixel(x, y);
        p[0] = p[1] = p[2] = p[3] = 255;
    }
    return img;
}

/// Column where row y is brightest (alpha-weighted centre).
double lineX(const EffectedImage& img, int y)
{
    double sum = 0;
    double weight = 0;
    for (int x = 0; x < img.image.width; ++x) {
        const double a = img.image.pixel(x, y)[3];
        sum += a * (x + 0.5);
        weight += a;
    }
    return weight > 0 ? sum / weight : -1;
}

RgbaImage checker(int w, int h, int cell)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = ((x / cell) + (y / cell)) % 2 ? 255 : 0;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = v;
        }
    }
    return img;
}

} // namespace

TEST_CASE("transform effects are registered in their category", "[effects][transform-effects]")
{
    for (const char* t : {et::kRaster, et::kMosaic, et::kCrop, et::kScale, et::kRotate, et::kFlip, et::kVibrate}) {
        INFO(t);
        const model::EffectInfo* info = model::findEffectInfo(t);
        REQUIRE(info);
        CHECK(info->category == model::EffectCategory::Transform);
        CHECK_FALSE(info->description.empty());
        CHECK(model::validateEffectInfo(*info).empty());
    }
    // Scale and rotate pivots are dragged on the preview, relative to the object's position.
    for (const char* t : {et::kScale, et::kRotate}) {
        const model::EffectParamInfo* c = model::findEffectInfo(t)->param("center");
        REQUIRE(c);
        CHECK(c->previewHandle);
        CHECK(c->handleOrigin == model::EffectParamInfo::HandleOrigin::ObjectAnchor);
    }
    CHECK(model::findEffectInfo(et::kRadialBlur)->param("center")->handleOrigin ==
          model::EffectParamInfo::HandleOrigin::ImageCenter);
}

TEST_CASE("raster: waves per row or column, waveforms, speed over time", "[effects][transform-effects]")
{
    const RgbaImage src = vline(41, 100, 20); // line centre at x = 20.5
    const Effect e = fx(et::kRaster, {{"amplitude", 10}, {"period", 40}, {"speed", 0}});
    const EffectedImage out = run(src, e);
    REQUIRE(out.image.width == 41 + 2 * 10); // grows by the amplitude, centre kept
    CHECK(out.image.height == 100);
    CHECK(out.offsetX == 0.0);
    const double centre = 20.5 + 10;
    // Row 9.5 / 40 = 0.2375 cycles ~ crest (sin ~ 1): shifted right by ~10.
    CHECK(std::abs(lineX(out, 9) - (centre + 10 * std::sin(2 * 3.14159265 * 9.5 / 40))) < 0.6);
    CHECK(std::abs(lineX(out, 29) - (centre + 10 * std::sin(2 * 3.14159265 * 29.5 / 40))) < 0.6);
    CHECK(std::abs(lineX(out, 0) - (centre + 10 * std::sin(2 * 3.14159265 * 0.5 / 40))) < 0.6);

    // Square wave: whole halves shifted by +A and -A.
    const EffectedImage sq = run(src, fx(et::kRaster, {{"amplitude", 10}, {"period", 40}, {"speed", 0}, {"waveform", 3}}));
    CHECK(std::abs(lineX(sq, 5) - (centre + 10)) < 0.01);
    CHECK(std::abs(lineX(sq, 25) - (centre - 10)) < 0.01);
    // Phase 90° = a quarter period earlier.
    const EffectedImage ph = run(src, fx(et::kRaster, {{"amplitude", 10}, {"period", 40}, {"speed", 0}, {"phase", 90}}));
    CHECK(std::abs(lineX(ph, 0) - lineX(out, 10)) < 0.6);
    // Speed: after a quarter second at 1 cycle/s the wave moved a quarter period.
    EffectContext later;
    later.localSeconds = 0.25;
    const Effect moving = fx(et::kRaster, {{"amplitude", 10}, {"period", 40}, {"speed", 1}});
    CHECK(std::abs(lineX(run(src, moving, later), 0) - lineX(out, 10)) < 0.6);
    CHECK(run(src, moving).image.pixels != run(src, moving, later).image.pixels);

    // Columns + Y deformation: a horizontal line becomes a vertical wave.
    RgbaImage hline(100, 21, 0, 0, 0, 0);
    for (int x = 0; x < 100; ++x) {
        hline.pixel(x, 10)[3] = 255;
    }
    const EffectedImage col = run(hline, fx(et::kRaster, {{"amplitude", 5}, {"period", 40}, {"speed", 0},
                                                          {"direction", 1}, {"deformX", 0}, {"deformY", 100}}));
    CHECK(col.image.width == 100);
    CHECK(col.image.height == 21 + 2 * 5);
    // Column 9: crest, the line is about 5 px lower.
    double sum = 0;
    double weight = 0;
    for (int y = 0; y < col.image.height; ++y) {
        sum += col.image.pixel(9, y)[3] * (y + 0.5);
        weight += col.image.pixel(9, y)[3];
    }
    CHECK(std::abs(sum / weight - (10.5 + 5 + 5 * std::sin(2 * 3.14159265 * 9.5 / 40))) < 0.6);
    // Strength scales; object scale too.
    CHECK(run(src, fx(et::kRaster, {{"amplitude", 10}, {"strength", 50}})).image.width == 41 + 2 * 5);
    EffectContext big;
    big.scaleX = big.scaleY = 2;
    CHECK(run(src, e, big).image.width == 41 + 2 * 20);
    CHECK(identity(fx(et::kRaster, {{"amplitude", 0}})));
    CHECK(identity(fx(et::kRaster, {{"deformX", 0}, {"deformY", 0}})));
}

TEST_CASE("mosaic: cell averages from the centre, size per axis, strength, alpha", "[effects][transform-effects]")
{
    // A 2 px checker with 4 px cells: every cell averages to mid grey.
    const EffectedImage grey = run(checker(16, 8, 2), fx(et::kMosaic, {{"size", 4}}));
    for (std::size_t i = 0; i < grey.image.pixels.size(); i += 4) {
        CHECK(std::abs(grey.image.pixels[i] - 128) <= 1);
        CHECK(grey.image.pixels[i + 3] == 255);
    }
    // The grid starts at the image centre (a cell edge is on the centre), so
    // with a 6 px image and 4 px cells: x 0..2 and x 3..5.
    RgbaImage ramp(6, 1);
    for (int x = 0; x < 6; ++x) {
        ramp.pixel(x, 0)[0] = static_cast<std::uint8_t>(x * 10);
    }
    const EffectedImage cells = run(ramp, fx(et::kMosaic, {{"size", 4}}));
    CHECK(cells.image.pixel(0, 0)[0] == cells.image.pixel(2, 0)[0]); // cell [-1, 3)
    CHECK(cells.image.pixel(0, 0)[0] == 10);                         // (0 + 10 + 20) / 3
    CHECK(cells.image.pixel(3, 0)[0] == 40);                         // cell [3, 7): (30 + 40 + 50) / 3
    // Different X and Y sizes.
    RgbaImage rows(16, 16);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            rows.pixel(x, y)[0] = static_cast<std::uint8_t>(y * 10 + x);
        }
    }
    const EffectedImage wide = run(rows, fx(et::kMosaic, {{"size", 4}, {"vertical", 25}})); // 4 x 1 cells
    CHECK(wide.image.pixel(0, 0)[0] == wide.image.pixel(3, 0)[0]);
    CHECK(wide.image.pixel(0, 1)[0] == wide.image.pixel(0, 0)[0] + 10); // rows stay separate
    // Transparent parts: alpha is averaged, colour comes from the opaque part.
    RgbaImage half(8, 8, 0, 0, 0, 0); // top-left cell (x, y 0..3): upper half opaque red
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 4; ++x) {
            half.pixel(x, y)[0] = 255;
            half.pixel(x, y)[3] = 255;
        }
    }
    const EffectedImage avg = run(half, fx(et::kMosaic, {{"size", 4}}));
    CHECK(avg.image.pixel(3, 3)[0] == 255); // no dark fringe from the transparent part
    CHECK(std::abs(avg.image.pixel(3, 3)[3] - 128) <= 1);
    // Strength 50 %: halfway to the cell colour.
    const EffectedImage soft = run(checker(4, 4, 1), fx(et::kMosaic, {{"size", 4}, {"strength", 50}}));
    CHECK(std::abs(soft.image.pixel(0, 0)[0] - 64) <= 1);
    CHECK(identity(fx(et::kMosaic, {{"strength", 0}})));
    CHECK(identity(fx(et::kMosaic, {{"mix", 100}})));
}

TEST_CASE("scale and rotate: pivot, interpolation; old projects unchanged", "[effects][transform-effects]")
{
    const RgbaImage src = checker(8, 6, 2);
    // Old projects (without centre and interpolation) behave as before: pivot at the object's position.
    Effect oldScale = fx(et::kScale, {{"scale", 200}});
    Effect loaded = oldScale;
    for (const char* k : {"center.x", "center.y", "interpolation"}) {
        loaded.params.erase(k);
    }
    model::normalizeEffect(loaded);
    CHECK(loaded == oldScale);
    EffectedImage before;
    before.image = src;
    before.offsetX = 4; // e.g. after a crop
    applyVideoEffects(before, {loaded}, {});
    CHECK(before.offsetX == 8.0); // offset doubled around the object's position
    CHECK(before.image.width == 16);

    // Pivot (10, 0) object px, object scale 1: the image centre moves away from it.
    EffectedImage pivoted;
    pivoted.image = src;
    applyVideoEffects(pivoted, {fx(et::kScale, {{"scale", 200}, {"center.x", 10}})}, {});
    CHECK(pivoted.offsetX == -10.0); // 10 + (0 - 10) * 2
    CHECK(pivoted.offsetY == 0.0);
    EffectContext half;
    half.scaleX = half.scaleY = 0.5; // pivot in object pixels: 10 -> 5 image pixels
    EffectedImage scaledPivot;
    scaledPivot.image = src;
    applyVideoEffects(scaledPivot, {fx(et::kScale, {{"scale", 200}, {"center.x", 10}})}, half);
    CHECK(scaledPivot.offsetX == -5.0);

    // Nearest: a 2 px checker scaled x4 stays pure black / white.
    const EffectedImage dots = run(src, fx(et::kScale, {{"scale", 400}, {"interpolation", 1}}));
    for (std::size_t i = 0; i < dots.image.pixels.size(); i += 4) {
        CHECK((dots.image.pixels[i] == 0 || dots.image.pixels[i] == 255));
        CHECK(dots.image.pixels[i + 3] == 255);
    }
    CHECK(dots.image.pixel(7, 0)[0] == 0);
    CHECK(dots.image.pixel(8, 0)[0] == 255);
    bool smoothHasGrey = false;
    const EffectedImage smooth = run(src, fx(et::kScale, {{"scale", 400}}));
    for (std::size_t i = 0; i < smooth.image.pixels.size(); i += 4) {
        smoothHasGrey = smoothHasGrey || (smooth.image.pixels[i] > 10 && smooth.image.pixels[i] < 245);
    }
    CHECK(smoothHasGrey);
    CHECK(identity(fx(et::kScale)));

    // Rotation 180° around (10, 0): the centre goes to (20, 0).
    EffectedImage turned;
    turned.image = src;
    applyVideoEffects(turned, {fx(et::kRotate, {{"angle", 180}, {"center.x", 10}})}, {});
    CHECK(std::abs(turned.offsetX - 20.0) < 1e-9);
    CHECK(std::abs(turned.offsetY) < 1e-9);
    // 90° clockwise (on screen, y down) around (0, -10): the centre (0, 0),
    // 10 px below the pivot, swings to its left: (-10, -10).
    EffectedImage quarter;
    quarter.image = src;
    applyVideoEffects(quarter, {fx(et::kRotate, {{"angle", 90}, {"center.y", -10}})}, {});
    CHECK(std::abs(quarter.offsetX + 10.0) < 1e-9);
    CHECK(std::abs(quarter.offsetY + 10.0) < 1e-9);
    // Old rotate effects (no centre): same pixels and offsets as before.
    Effect oldRot = fx(et::kRotate, {{"angle", 30}});
    oldRot.params.erase("center.x");
    oldRot.params.erase("center.y");
    model::normalizeEffect(oldRot);
    EffectedImage r1;
    r1.image = src;
    r1.offsetX = 3;
    applyVideoEffects(r1, {oldRot}, {});
    const double rad = 30 * 3.14159265358979323846 / 180;
    CHECK(std::abs(r1.offsetX - 3 * std::cos(rad)) < 1e-9);
    CHECK(std::abs(r1.offsetY - 3 * std::sin(rad)) < 1e-9);
    CHECK(identity(fx(et::kRotate, {{"angle", 360}})));
}

TEST_CASE("shake: reproducible, regular or random, smooth or stepped", "[effects][transform-effects]")
{
    const RgbaImage src(4, 4, 255, 255, 255, 255);
    auto offsetAt = [&](const Effect& e, double t, std::uint64_t seed = 42) {
        EffectContext ctx;
        ctx.localSeconds = t;
        ctx.seed = seed;
        const EffectedImage out = run(src, e, ctx);
        CHECK(out.image.pixels == src.pixels); // the picture itself is unchanged
        return std::pair{out.offsetX, out.offsetY};
    };
    // Regular (randomness 0): x = A sin(2π f t), y a quarter turn ahead.
    const Effect regular = fx(et::kVibrate, {{"randomness", 0}, {"frequency", 2}});
    auto [x0, y0] = offsetAt(regular, 0.0);
    CHECK(std::abs(x0) < 1e-9);
    CHECK(std::abs(y0 - 10.0) < 1e-9);
    auto [x1, y1] = offsetAt(regular, 0.125); // a quarter cycle at 2 Hz
    CHECK(std::abs(x1 - 10.0) < 1e-9);
    CHECK(std::abs(y1) < 1e-9);

    // Random: the same time and seed give the same offset; another seed another one.
    const Effect random = fx(et::kVibrate);
    CHECK(offsetAt(random, 0.37) == offsetAt(random, 0.37));
    CHECK(offsetAt(random, 0.37) != offsetAt(random, 0.37, 43));
    Effect other = random;
    other.id = Uuid::generate(); // another effect on the same object shakes differently
    CHECK(offsetAt(random, 0.37) != offsetAt(other, 0.37));
    // Within the amplitude, smooth over time, and actually moving.
    double maxStep = 0;
    double travel = 0;
    std::pair<double, double> prev = offsetAt(random, 0.0);
    for (int i = 1; i <= 300; ++i) {
        const auto cur = offsetAt(random, i / 300.0);
        CHECK(std::abs(cur.first) <= 10.0);
        CHECK(std::abs(cur.second) <= 10.0);
        maxStep = std::max(maxStep, std::abs(cur.first - prev.first));
        travel += std::abs(cur.first - prev.first);
        prev = cur;
    }
    CHECK(maxStep < 1.0); // 10 Hz sampled at 300 per second: small steps
    CHECK(travel > 10.0);
    // Stepped: constant within a step (1/10 s), jumps between steps.
    const Effect stepped = fx(et::kVibrate, {{"mode", 1}});
    CHECK(offsetAt(stepped, 0.01) == offsetAt(stepped, 0.09));
    CHECK(offsetAt(stepped, 0.09) != offsetAt(stepped, 0.11));
    // Object scale and strength scale the distance.
    EffectContext ctx;
    ctx.scaleX = ctx.scaleY = 2;
    EffectedImage scaled;
    scaled.image = src;
    applyVideoEffects(scaled, {regular}, ctx);
    CHECK(std::abs(scaled.offsetY - 20.0) < 1e-9);
    CHECK(std::abs(offsetAt(fx(et::kVibrate, {{"randomness", 0}, {"strength", 50}}), 0.0).second - 5.0) < 1e-9);
    CHECK(identity(fx(et::kVibrate, {{"strength", 0}})));
    CHECK(identity(fx(et::kVibrate, {{"amplitudeX", 0}, {"amplitudeY", 0}})));

    // In a project: the shaking object is drawn at different places on different frames.
    model::Project p;
    model::Clip text;
    text.id = Uuid::generate();
    text.kind = model::ClipKind::Text;
    text.text = "x";
    text.duration = 60;
    text.effects = {fx(et::kVibrate)};
    p.mainScene().timeline.tracks[0].clips.push_back(text);
    const FramePlan a = buildFramePlan(p, 3, 1920, 1080);
    const FramePlan b = buildFramePlan(p, 7, 1920, 1080);
    REQUIRE(a.layers.size() == 1);
    EffectedImage ia = applyLayerEffects(a.layers[0], src);
    EffectedImage ib = applyLayerEffects(b.layers[0], src);
    CHECK((ia.offsetX != ib.offsetX || ia.offsetY != ib.offsetY));
    // ...and the same place every time a frame is rendered again.
    CHECK(applyLayerEffects(buildFramePlan(p, 3, 1920, 1080).layers[0], src).offsetX == ia.offsetX);
}

TEST_CASE("transform effects give the same pixels with any number of threads", "[effects][transform-effects]")
{
    const RgbaImage src = checker(150, 90, 3);
    const std::vector<Effect> chain = {fx(et::kRaster), fx(et::kMosaic, {{"size", 7}, {"strength", 70}}),
                                       fx(et::kScale, {{"scale", 130}, {"center.x", 5}}),
                                       fx(et::kRotate, {{"angle", 20}, {"center.y", 8}}), fx(et::kVibrate)};
    EffectContext ctx;
    ctx.localSeconds = 0.4;
    ctx.seed = 7;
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
    CHECK(one.offsetX == many.offsetX);
    CHECK(one.offsetY == many.offsetY);
}

TEST_CASE("flip: mirror, luminance, hue and alpha", "[effects][transform-effects]")
{
    // 3 x 2: distinct pixels.
    RgbaImage img(3, 2, 0, 0, 0, 255);
    auto set = [&](int x, int y, int r, int g, int b, int a) {
        std::uint8_t* p = img.pixel(x, y);
        p[0] = static_cast<std::uint8_t>(r);
        p[1] = static_cast<std::uint8_t>(g);
        p[2] = static_cast<std::uint8_t>(b);
        p[3] = static_cast<std::uint8_t>(a);
    };
    set(0, 0, 255, 0, 0, 255);   // red, top left
    set(2, 0, 0, 0, 255, 255);   // blue, top right
    set(0, 1, 0, 255, 0, 128);   // green, half transparent, bottom left
    set(1, 1, 255, 255, 255, 0); // transparent
    const Effect none = fx(et::kFlip, {{"horizontal", 0}});
    CHECK(identity(none));
    CHECK_FALSE(identity(fx(et::kFlip))); // left-right is on by default

    const EffectedImage h = run(img, fx(et::kFlip, {{"horizontal", 1}}));
    CHECK(h.image.pixel(2, 0)[0] == 255); // red moved to the right
    CHECK(h.image.pixel(0, 0)[2] == 255);
    CHECK(h.image.pixel(2, 1)[3] == 128);
    CHECK(h.offsetX == 0.0); // around the picture's centre
    const EffectedImage v = run(img, fx(et::kFlip, {{"horizontal", 0}, {"vertical", 1}}));
    CHECK(v.image.pixel(0, 1)[0] == 255);
    CHECK(v.image.pixel(0, 0)[1] == 255);
    CHECK(v.image.pixel(0, 0)[3] == 128);
    const EffectedImage both = run(img, fx(et::kFlip, {{"horizontal", 1}, {"vertical", 1}}));
    CHECK(both.image.pixel(2, 1)[0] == 255); // = 180° turn

    // 輝度反転: black <-> white, colours keep their hue (red stays reddish).
    const EffectedImage l = run(img, fx(et::kFlip, {{"horizontal", 0}, {"luminance", 1}}));
    CHECK(l.image.pixel(1, 0)[0] == 255); // black -> white
    CHECK(l.image.pixel(1, 0)[1] == 255);
    const std::uint8_t* red = l.image.pixel(0, 0);
    CHECK(red[0] == 255);
    CHECK(red[1] > 100); // brighter (red's luminance 76 -> 179)
    CHECK(red[0] > red[1]);
    CHECK(red[1] == red[2]);
    // 色相反転: red -> cyan-ish with the same luminance.
    const EffectedImage hu = run(img, fx(et::kFlip, {{"horizontal", 0}, {"hue", 1}}));
    const std::uint8_t* cyan = hu.image.pixel(0, 0);
    CHECK(cyan[0] == 0);
    CHECK(cyan[1] > 100);
    CHECK(cyan[1] == cyan[2]);
    CHECK(hu.image.pixel(1, 0)[0] == 0); // grey (black) stays
    // 透明度反転: every pixel.
    const EffectedImage a = run(img, fx(et::kFlip, {{"horizontal", 0}, {"alpha", 1}}));
    CHECK(a.image.pixel(0, 0)[3] == 0);
    CHECK(a.image.pixel(0, 1)[3] == 127);
    CHECK(a.image.pixel(1, 1)[3] == 255);
    CHECK(a.image.pixel(1, 1)[0] == 255); // its colour shows now
    // Odd sizes, large images (parallel rows): mirroring twice gives the original.
    const RgbaImage big = checker(257, 131, 7);
    const EffectedImage once = run(big, fx(et::kFlip, {{"vertical", 1}}));
    CHECK(once.image.pixels != big.pixels);
    CHECK(run(once.image, fx(et::kFlip, {{"vertical", 1}})).image.pixels == big.pixels);
}
