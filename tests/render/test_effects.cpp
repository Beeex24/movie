#include "destiny/render/AudioPlan.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <new>
#include <stdexcept>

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
    for (const model::EffectInfo* info : model::effectCatalog()) {
        INFO(info->type);
        if (info->target == model::EffectTarget::Audio) {
            CHECK_FALSE(findVideoProcessor(info->type));
            CHECK(findAudioGain(info->type));
            continue;
        }
        if (info->target == model::EffectTarget::Transition) {
            CHECK_FALSE(findVideoProcessor(info->type));
            CHECK(findTransitionProcessor(info->type));
            continue;
        }
        if (info->target == model::EffectTarget::Generator) {
            CHECK_FALSE(findVideoProcessor(info->type)); // drawn by the app (シェイプ)
            continue;
        }
        REQUIRE(findVideoProcessor(info->type));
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
    // The seed is stable per object and differs between objects.
    CHECK(l.effectContext.seed == std::hash<Uuid>{}(text.id));
    CHECK(buildFramePlan(p, 50, 960, 540).layers[0].effectContext.seed == l.effectContext.seed);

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

namespace {

/// Test processor: inverts red, counts calls, identity when "amount" is 0.
class CountingInvert final : public VideoEffectProcessor {
public:
    mutable std::atomic<int> calls{0};
    void process(EffectedImage& img, const model::Effect& e, const EffectContext&) const override
    {
        ++calls;
        for (int y = 0; y < img.image.height; ++y) {
            for (int x = 0; x < img.image.width; ++x) {
                img.image.pixel(x, y)[0] = static_cast<std::uint8_t>(255 - img.image.pixel(x, y)[0]);
            }
        }
        img.offsetX += e.value("amount");
    }
    [[nodiscard]] bool isIdentity(const model::Effect& e) const override { return e.value("amount") == 0.0; }
};

model::EffectInfo testInfo(const char* type, model::EffectTarget target = model::EffectTarget::Visual)
{
    model::EffectInfo i;
    i.type = type;
    i.name = type;
    i.target = target;
    model::EffectParamInfo p;
    p.key = "amount";
    p.label = "量";
    p.min = 0;
    p.max = 10;
    p.defaultValue = 1;
    i.params = {p};
    return i;
}

} // namespace

TEST_CASE("registering effects: validation, identity skip, trace, generic audio gain", "[effects][effect-system]")
{
    auto proc = std::make_shared<CountingInvert>();
    // Invalid definitions register nothing.
    CHECK_FALSE(registerEffect({testInfo("rtest.noproc"), nullptr, std::nullopt, nullptr}).empty());
    CHECK_FALSE(model::findEffectInfo("rtest.noproc"));
    CHECK_FALSE(registerEffect({testInfo("rtest.audio-nogain", model::EffectTarget::Audio), nullptr, std::nullopt, nullptr}).empty());
    CHECK_FALSE(registerEffect({testInfo("bad id"), proc, std::nullopt, nullptr}).empty());
    CHECK_FALSE(registerEffect({testInfo(model::effect_type::kBlur), proc, std::nullopt, nullptr}).empty()); // taken
    REQUIRE(registerEffect({testInfo("rtest.invert"), proc, std::nullopt, nullptr}).empty());
    CHECK(findVideoProcessor("rtest.invert") == proc.get());
    CHECK_FALSE(registerEffect({testInfo("rtest.invert"), proc, std::nullopt, nullptr}).empty()); // twice

    Effect a = model::makeEffect(*model::findEffectInfo("rtest.invert"));
    Effect zero = a;
    zero.id = Uuid::generate();
    zero.params["amount"] = 0; // identity: skipped
    Effect off = a;
    off.id = Uuid::generate();
    off.enabled = false;

    EffectedImage img;
    img.image = gradient(8, 4);
    const RgbaImage original = img.image;
    EffectTrace trace;
    int skipped = 0; // the engine adds to the caller's count
    applyVideoEffects(img, {a, zero, off}, {}, &skipped, &trace);
    CHECK(proc->calls == 1);
    CHECK(skipped == 0);
    CHECK(img.offsetX == 1.0);
    CHECK(img.image.pixel(0, 0)[0] == 255 - original.pixel(0, 0)[0]);
    // Trace: input and the result after each effect (for comparison views).
    CHECK(trace.before.image.pixel(0, 0)[0] == original.pixel(0, 0)[0]);
    REQUIRE(trace.after.size() == 3);
    CHECK(trace.after[0].image.pixel(0, 0)[0] == img.image.pixel(0, 0)[0]);
    CHECK(trace.after[2].offsetX == 1.0);

    // Function processors.
    REQUIRE(registerEffect({testInfo("rtest.fn"),
                            makeProcessor([](EffectedImage& i, const Effect&, const EffectContext& c) {
                                i.offsetY = static_cast<double>(c.seed % 100);
                            }),
                            std::nullopt, nullptr})
                .empty());
    EffectedImage img2;
    img2.image = RgbaImage(2, 2);
    EffectContext ctx;
    ctx.seed = 1234;
    applyVideoEffects(img2, {model::makeEffect(*model::findEffectInfo("rtest.fn"))}, ctx);
    CHECK(img2.offsetY == 34.0);

    // An audio effect from outside the built-ins affects the gain through its definition.
    auto gainInfo = testInfo("rtest.gain", model::EffectTarget::Audio);
    gainInfo.params[0].max = 200;
    gainInfo.params[0].defaultValue = 100;
    REQUIRE(registerEffect({gainInfo, nullptr, AudioGainDefinition{"amount", 0.01, 0, 200}, nullptr}).empty());
    Effect g = model::makeEffect(*model::findEffectInfo("rtest.gain"));
    g.params["amount"] = 50;
    Effect vol = fx(model::effect_type::kVolume, {{"gain", 200}});
    CHECK(std::abs(audioEffectGain({g, vol}) - 1.0) < 1e-12);
    g.enabled = false;
    CHECK(std::abs(audioEffectGain({g, vol}) - 2.0) < 1e-12);
}

namespace {

/// A backend that claims blur, then declines, throws or "does" it.
class FakeGpu final : public GpuEffectBackend {
public:
    enum class Mode { Decline, Throw, Paint };
    Mode mode = Mode::Decline;
    int calls = 0;
    [[nodiscard]] bool supports(std::string_view type) const override { return type == model::effect_type::kBlur; }
    bool process(EffectedImage& img, const model::Effect&, const EffectContext&) override
    {
        ++calls;
        if (mode == Mode::Throw) {
            throw std::runtime_error("device lost");
        }
        if (mode == Mode::Paint) {
            img.image = RgbaImage(1, 1, 1, 2, 3, 255);
            return true;
        }
        return false;
    }
};

class ThrowingProcessor final : public VideoEffectProcessor {
public:
    void process(EffectedImage&, const model::Effect&, const EffectContext&) const override
    {
        throw std::bad_alloc();
    }
};

} // namespace

TEST_CASE("GPU backends are optional: decline or failure falls back to the CPU; failing effects are skipped",
          "[effects][gpu-fallback]")
{
    const RgbaImage src = gradient(16, 8);
    const auto blur = fx(model::effect_type::kBlur, {{"radius", 3}});
    EffectedImage cpu;
    cpu.image = src;
    applyVideoEffects(cpu, {blur}, {});

    auto fake = std::make_shared<FakeGpu>();
    std::vector<std::string> errors;
    setEffectErrorHandler([&](const std::string& type, const std::string& msg) { errors.push_back(type + ": " + msg); });
    setGpuBackend(fake);
    for (auto mode : {FakeGpu::Mode::Decline, FakeGpu::Mode::Throw}) {
        fake->mode = mode;
        EffectedImage img;
        img.image = src;
        applyVideoEffects(img, {blur}, {});
        CHECK(img.image.pixels == cpu.image.pixels); // the CPU result, nothing lost
    }
    CHECK(fake->calls == 2);
    REQUIRE(errors.size() == 1); // the exception was reported
    CHECK(errors[0].find("device lost") != std::string::npos);
    // Effects the backend does not claim never reach it.
    EffectedImage inv;
    inv.image = src;
    applyVideoEffects(inv, {fx(model::effect_type::kInvert, {})}, {});
    CHECK(fake->calls == 2);
    // When it does the work, its result is used.
    fake->mode = FakeGpu::Mode::Paint;
    EffectedImage painted;
    painted.image = src;
    applyVideoEffects(painted, {blur}, {});
    CHECK(painted.image.width == 1);
    setGpuBackend(nullptr);

    // A processor that throws (e.g. out of memory): skipped and reported, the others still run.
    model::EffectInfo info;
    info.type = "rtest.throws";
    info.name = "throws";
    REQUIRE(registerEffect({info, std::make_shared<ThrowingProcessor>(), std::nullopt, nullptr}).empty());
    int skipped = 0;
    EffectedImage chain;
    chain.image = src;
    applyVideoEffects(chain, {model::makeEffect(*model::findEffectInfo("rtest.throws")), fx(model::effect_type::kInvert, {})},
                      {}, &skipped);
    CHECK(skipped == 1);
    CHECK(chain.image.pixel(0, 0)[0] == 255 - src.pixel(0, 0)[0]); // the invert still ran
    CHECK(errors.size() == 2);
    setEffectErrorHandler(nullptr);

    // parallelFor carries exceptions from worker threads back to the caller.
    CHECK_THROWS_AS(parallelFor(1000, 1, [](int b, int) {
                        if (b > 500) {
                            throw std::runtime_error("x");
                        }
                    }),
                    std::runtime_error);
}

TEST_CASE("draft quality: heavy effects use less work, light ones are unchanged", "[effects][draft]")
{
    const RgbaImage src = gradient(80, 50);
    EffectContext full;
    EffectContext draft;
    draft.draft = true;
    auto runWith = [&](const model::Effect& e, const EffectContext& c) {
        EffectedImage img;
        img.image = src;
        applyVideoEffects(img, {e}, c);
        return img.image.pixels;
    };
    for (const char* t : {model::effect_type::kRadialBlur, model::effect_type::kLensBlur, model::effect_type::kMotionBlur,
                          model::effect_type::kDiffuse}) {
        INFO(t);
        CHECK(runWith(fx(t, {}), full) != runWith(fx(t, {}), draft));
    }
    CHECK(runWith(fx(model::effect_type::kInvert, {}), full) == runWith(fx(model::effect_type::kInvert, {}), draft));
    // The plan only marks layers with effects (identical plans otherwise).
    model::Project p;
    model::Clip text;
    text.id = Uuid::generate();
    text.kind = model::ClipKind::Text;
    text.text = "x";
    text.duration = 30;
    p.mainScene().timeline.tracks[0].clips.push_back(text);
    FramePlan plain = buildFramePlan(p, 0, 320, 180);
    FramePlan marked = plain;
    setDraft(marked, true);
    CHECK(marked == plain);
    p.mainScene().timeline.tracks[0].clips[0].effects = {fx(model::effect_type::kBlur, {})};
    FramePlan withFx = buildFramePlan(p, 0, 320, 180);
    setDraft(withFx, true);
    CHECK(withFx.layers[0].effectContext.draft);
}

TEST_CASE("stability: every effect with random values on odd sizes", "[effects][stability]")
{
    // Random values inside each parameter's range, tiny / thin / transparent
    // pictures, object scales from tiny to large: no crash, no exception,
    // results within the size limit (also run under AddressSanitizer).
    std::uint64_t state = 12345;
    auto next = [&] {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state >> 11) / static_cast<double>(1ull << 53);
    };
    const RgbaImage pictures[] = {RgbaImage(1, 1, 200, 10, 10, 255), RgbaImage(1, 37, 0, 0, 0, 0), gradient(23, 2),
                                  gradient(31, 19)};
    int runs = 0;
    for (const model::EffectInfo* info : model::effectCatalog()) {
        if (info->target != model::EffectTarget::Visual || info->type.rfind("destiny.", 0) != 0) {
            continue;
        }
        for (int round = 0; round < 4; ++round) {
            model::Effect e = model::makeEffect(*info);
            for (const auto& p : info->params) {
                for (const std::string& key : p.numericKeys()) {
                    double v = p.min + (p.max - p.min) * next();
                    if (p.type == model::EffectParamType::Integer || p.type == model::EffectParamType::Choice ||
                        p.type == model::EffectParamType::Bool) {
                        v = std::round(v);
                    }
                    if (p.type == model::EffectParamType::Color) {
                        v = std::floor(next() * 4294967295.0);
                    }
                    // Keep the very large pixel values moderate so the test stays quick.
                    if (p.unit == "px" && v > 60) {
                        v = 60 * next();
                    }
                    e.params[key] = v;
                }
            }
            model::normalizeEffect(e);
            EffectContext ctx;
            ctx.scaleX = 0.05 + 3.0 * next();
            ctx.scaleY = 0.05 + 3.0 * next();
            ctx.localSeconds = 100.0 * next();
            ctx.remainingSeconds = 10.0 * next();
            ctx.seed = state;
            ctx.draft = next() < 0.3;
            for (const RgbaImage& pic : pictures) {
                INFO(info->type << " round " << round);
                EffectedImage img;
                img.image = pic;
                int skipped = 0;
                CHECK_NOTHROW(applyVideoEffects(img, {e}, ctx, &skipped));
                CHECK(skipped == 0);
                CHECK(img.image.width <= 16384); // the effects' size limit
                CHECK(img.image.height <= 16384);
                CHECK(img.image.pixels.size() == static_cast<std::size_t>(img.image.width) *
                                                     static_cast<std::size_t>(img.image.height) * 4);
                CHECK(std::isfinite(img.offsetX));
                CHECK(std::isfinite(img.offsetY));
                ++runs;
            }
        }
    }
    CHECK(runs > 350);
}
