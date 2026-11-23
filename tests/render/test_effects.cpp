#include "destiny/render/AudioPlan.h"
#include "destiny/render/Effects.h"
#include "destiny/render/FramePlan.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>

using namespace destiny;
using namespace destiny::render;
using model::Effect;

namespace {

Effect fx(const char* type, std::initializer_list<std::pair<const char*, double>> values = {})
{
    Effect e = model::makeEffect(*model::findEffectInfo(type));
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

RgbaImage gradient(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 255 / std::max(1, w - 1));
            p[1] = static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1));
            p[2] = static_cast<std::uint8_t>((x * 7 + y * 13) % 256);
            p[3] = 255;
        }
    }
    return img;
}

EffectedImage run(RgbaImage img, std::vector<Effect> effects, EffectContext ctx = {})
{
    EffectedImage e;
    e.image = std::move(img);
    applyVideoEffects(e, effects, ctx);
    return e;
}

bool samePixels(const RgbaImage& a, const RgbaImage& b, int tolerance = 0)
{
    if (a.width != b.width || a.height != b.height) {
        return false;
    }
    for (std::size_t i = 0; i < a.pixels.size(); ++i) {
        if (std::abs(a.pixels[i] - b.pixels[i]) > tolerance) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("every visual effect has a processor, defaults change nothing visible", "[effects]")
{
    for (const auto& info : model::effectCatalog()) {
        INFO(info.type);
        if (info.target == model::EffectTarget::Audio) {
            CHECK_FALSE(findVideoEffect(info.type));
            continue;
        }
        REQUIRE(findVideoEffect(info.type));
    }
    const RgbaImage src = gradient(40, 30);
    for (const char* t : {model::effect_type::kColor, model::effect_type::kCrop, model::effect_type::kScale,
                          model::effect_type::kRotate}) {
        INFO(t);
        const auto out = run(src, {fx(t)});
        CHECK(samePixels(out.image, src));
        CHECK(out.offsetX == 0.0);
    }
    // Disabled effects are not applied.
    Effect off = fx(model::effect_type::kColor, {{"saturation", 0}});
    off.enabled = false;
    CHECK(samePixels(run(src, {off}).image, src));
}

TEST_CASE("color correction", "[effects]")
{
    RgbaImage img(1, 1, 200, 50, 10, 255);
    ColorAdjust grey;
    grey.saturation = 0;
    adjustColor(img, grey);
    CHECK(std::abs(img.pixels[0] - img.pixels[1]) <= 1);
    CHECK(std::abs(img.pixels[1] - img.pixels[2]) <= 1);

    RgbaImage black(1, 1, 0, 0, 0, 255);
    ColorAdjust bright;
    bright.brightness = 100;
    adjustColor(black, bright);
    CHECK(std::abs(black.pixels[0] - 128) <= 1);

    RgbaImage mid(1, 1, 64, 64, 64, 255);
    ColorAdjust gamma;
    gamma.gamma = 2.0;
    adjustColor(mid, gamma);
    CHECK(std::abs(mid.pixels[0] - 128) <= 1); // 255 * sqrt(64/255)

    RgbaImage any(1, 1, 30, 220, 90, 77);
    ColorAdjust flat;
    flat.contrast = -100;
    adjustColor(any, flat);
    CHECK(std::abs(any.pixels[0] - 128) <= 1);
    CHECK(any.pixels[3] == 77); // alpha untouched

    RgbaImage colours = gradient(16, 16);
    const RgbaImage original = colours;
    ColorAdjust fullTurn;
    fullTurn.hue = 360;
    adjustColor(colours, fullTurn);
    CHECK(samePixels(colours, original, 1));
}

TEST_CASE("blur keeps flat areas, grows when not fixed and never darkens edges", "[effects]")
{
    RgbaImage flat(20, 10, 10, 120, 240, 255);
    const RgbaImage before = flat;
    blurImage(flat, 6, 6, false);
    CHECK(samePixels(flat, before)); // clamped edges: a flat picture stays flat

    RgbaImage square(10, 10, 255, 0, 0, 255);
    int padX = 0;
    int padY = 0;
    blurImage(square, 9, 9, true, &padX, &padY);
    CHECK(padX > 0);
    CHECK(padX == padY);
    CHECK(square.width == 10 + 2 * padX);
    CHECK(square.pixel(0, 0)[3] == 0);
    long alphaSum = 0;
    for (int y = 0; y < square.height; ++y) {
        for (int x = 0; x < square.width; ++x) {
            const std::uint8_t* p = square.pixel(x, y);
            alphaSum += p[3];
            if (p[3] > 8) {
                CHECK(p[0] >= 250); // premultiplied: semi-transparent pixels stay red
                CHECK(p[1] <= 3);
            }
        }
    }
    CHECK(std::abs(alphaSum - 100 * 255) < 100 * 255 / 50); // coverage preserved within 2%

    // Pixel parameters follow the object scale (and the preview scale).
    EffectContext half;
    half.scaleX = half.scaleY = 0.5;
    const auto full = run(RgbaImage(40, 40), {fx(model::effect_type::kBlur, {{"radius", 40}})});
    const auto small = run(RgbaImage(20, 20), {fx(model::effect_type::kBlur, {{"radius", 40}})}, half);
    const int fullPad = (full.image.width - 40) / 2;
    const int smallPad = (small.image.width - 20) / 2;
    CHECK(std::abs(fullPad - 2 * smallPad) <= 2);
    CHECK(full.offsetX == 0.0);

    const auto fixed = run(RgbaImage(40, 40), {fx(model::effect_type::kBlur, {{"radius", 40}, {"fixedSize", 1}})});
    CHECK(fixed.image.width == 40);
}

TEST_CASE("sharpen raises edge contrast and leaves flat areas", "[effects]")
{
    RgbaImage edge(20, 4, 100, 100, 100, 255);
    for (int y = 0; y < 4; ++y) {
        for (int x = 10; x < 20; ++x) {
            edge.pixel(x, y)[0] = edge.pixel(x, y)[1] = edge.pixel(x, y)[2] = 200;
        }
    }
    sharpenImage(edge, 1.0, 2, 2);
    CHECK(edge.pixel(9, 1)[0] < 100);  // dark side gets darker
    CHECK(edge.pixel(10, 1)[0] > 200); // bright side gets brighter
    CHECK(edge.pixel(0, 1)[0] == 100); // far from the edge: unchanged
    CHECK(edge.pixel(19, 1)[0] == 200);
}

TEST_CASE("crop cuts exact pixels and moves the centre", "[effects]")
{
    const RgbaImage src = gradient(40, 30);
    const auto out = run(src, {fx(model::effect_type::kCrop, {{"left", 4}, {"right", 10}, {"top", 2}})});
    REQUIRE(out.image.width == 26);
    REQUIRE(out.image.height == 28);
    CHECK(std::equal(out.image.pixel(0, 0), out.image.pixel(0, 0) + 4, src.pixel(4, 2)));
    CHECK(std::equal(out.image.pixel(25, 27), out.image.pixel(25, 27) + 4, src.pixel(29, 29)));
    CHECK(out.offsetX == -3.0); // (4 - 10) / 2
    CHECK(out.offsetY == 1.0);

    EffectContext twice;
    twice.scaleX = twice.scaleY = 2.0; // object shown at 200%: object pixels are 2 image pixels
    const auto scaled = run(gradient(80, 60), {fx(model::effect_type::kCrop, {{"left", 4}})}, twice);
    CHECK(scaled.image.width == 72);

    const auto gone = run(src, {fx(model::effect_type::kCrop, {{"left", 20}, {"right", 20}}),
                                fx(model::effect_type::kBlur)});
    CHECK(gone.image.empty());
}

TEST_CASE("scale and rotate effects", "[effects]")
{
    const RgbaImage src = gradient(30, 20);
    const auto big = run(src, {fx(model::effect_type::kScale, {{"scale", 200}, {"scaleY", 50}})});
    CHECK(big.image.width == 60);
    CHECK(big.image.height == 20);

    // 90 degrees: pixel exact, same as the lossless rotation.
    const auto r90 = run(src, {fx(model::effect_type::kRotate, {{"angle", 90}})});
    CHECK(samePixels(r90.image, rotateImage(src, 90)));
    const auto r270 = run(src, {fx(model::effect_type::kRotate, {{"angle", -90}})});
    CHECK(samePixels(r270.image, rotateImage(src, 270)));
    const auto r45 = run(RgbaImage(100, 100), {fx(model::effect_type::kRotate, {{"angle", 45}})});
    CHECK(std::abs(r45.image.width - 142) <= 1);

    // Effects run in order: crop then rotate moves the visible part around the anchor.
    const auto cropThenRotate = run(src, {fx(model::effect_type::kCrop, {{"right", 10}}),
                                          fx(model::effect_type::kRotate, {{"angle", 90}})});
    CHECK(std::abs(cropThenRotate.offsetX - 0.0) < 1e-9);
    CHECK(std::abs(cropThenRotate.offsetY - (-5.0)) < 1e-9);
    const auto rotateThenCrop = run(src, {fx(model::effect_type::kRotate, {{"angle", 90}}),
                                          fx(model::effect_type::kCrop, {{"right", 10}})});
    CHECK(rotateThenCrop.image.width == 10);
    CHECK(cropThenRotate.image.width == 20);

    // A stretched object rotates in object space (like AviUtl's filters).
    EffectContext stretched;
    stretched.scaleX = 2.0;
    stretched.scaleY = 1.0;
    const auto rs = run(RgbaImage(40, 10), {fx(model::effect_type::kRotate, {{"angle", 90}})}, stretched);
    CHECK(rs.image.width == 20);
    CHECK(rs.image.height == 20);
}

TEST_CASE("fade effect follows clip time", "[effects]")
{
    const Effect fade = fx(model::effect_type::kFade, {{"fadeIn", 1.0}, {"fadeOut", 2.0}});
    auto alphaAt = [&](double local, double remaining) {
        EffectContext c;
        c.localSeconds = local;
        c.remainingSeconds = remaining;
        return run(RgbaImage(2, 2, 9, 9, 9, 200), {fade}, c).image.pixels[3];
    };
    CHECK(alphaAt(0.0, 10) == 0);
    CHECK(std::abs(alphaAt(0.5, 10) - 100) <= 1);
    CHECK(alphaAt(3.0, 10) == 200);
    CHECK(std::abs(alphaAt(3.0, 1.0) - 100) <= 1);
    CHECK(alphaAt(3.0, 0.0) == 0);
}

TEST_CASE("frame plan and audio plan carry the effects", "[effects]")
{
    model::Project p;
    auto& tl = p.mainScene().timeline;
    model::Clip text;
    text.id = Uuid::generate();
    text.kind = model::ClipKind::Text;
    text.text = "x";
    text.start = 30;
    text.duration = 60;
    text.transform.scaleX = 2.0;
    Effect blur = fx(model::effect_type::kBlur);
    Effect off = fx(model::effect_type::kColor);
    off.enabled = false;
    text.effects = {blur, off};
    tl.tracks[0].clips.push_back(text);

    const FramePlan plan = buildFramePlan(p, 45, 960, 540); // half-resolution preview
    REQUIRE(plan.layers.size() == 1);
    const Layer& l = plan.layers[0];
    REQUIRE(l.effects.size() == 1);
    CHECK(l.effects[0] == blur);
    CHECK(l.effectContext.scaleX == 1.0);  // 2 x 0.5
    CHECK(l.effectContext.scaleY == 0.5);
    CHECK(l.effectContext.localSeconds == 0.5);
    CHECK(std::abs(l.effectContext.remainingSeconds - 44.0 / 30.0) < 1e-12);

    // Unknown (e.g. plugin) effects are skipped, not fatal.
    Effect unknown = blur;
    unknown.type = "vendor.missing";
    int skipped = 0;
    EffectedImage img;
    img.image = RgbaImage(4, 4);
    applyVideoEffects(img, {unknown}, {}, &skipped);
    CHECK(skipped == 1);
    CHECK(img.image.width == 4);

    std::vector<Effect> audio = {fx(model::effect_type::kVolume, {{"gain", 50}}),
                                 fx(model::effect_type::kVolume, {{"gain", 300}})};
    CHECK(std::abs(audioEffectGain(audio) - 1.5) < 1e-12);
    audio[1].enabled = false;
    CHECK(std::abs(audioEffectGain(audio) - 0.5) < 1e-12);
}
