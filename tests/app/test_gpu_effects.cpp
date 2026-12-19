// GPU versions of effects against their CPU versions. Needs OpenGL 3.3:
// skipped where there is none (e.g. the offscreen platform in CI). Run with
// a display, e.g.: xvfb-run -a env QT_QPA_PLATFORM=xcb destiny_ui_tests "[gpu]"

#include "gpu/GlEffectBackend.h"

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>

using namespace destiny;
using namespace destiny::render;
namespace et = model::effect_type;

namespace {

/// One backend per test case: it must be gone before QApplication (its
/// OpenGL thread talks to the display connection).
std::shared_ptr<ui::GlEffectBackend> g_backend;

std::shared_ptr<ui::GlEffectBackend> makeBackend()
{
    QString why;
    auto made = ui::GlEffectBackend::create(&why);
    if (!made) {
        WARN("OpenGL not available: " << why.toStdString());
    }
    return made;
}

std::shared_ptr<ui::GlEffectBackend> backend()
{
    return g_backend;
}

struct BackendScope {
    BackendScope() { g_backend = makeBackend(); }
    ~BackendScope()
    {
        setGpuBackend(nullptr);
        g_backend.reset();
    }
};

RgbaImage picture(int w, int h)
{
    RgbaImage img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = img.pixel(x, y);
            p[0] = static_cast<std::uint8_t>((x * 255) / std::max(1, w - 1));
            p[1] = static_cast<std::uint8_t>((y * 255) / std::max(1, h - 1));
            p[2] = static_cast<std::uint8_t>(((x / 7 + y / 5) % 2) ? 220 : 30);
            p[3] = static_cast<std::uint8_t>(x < 5 ? 0 : (x < 12 ? 100 : 255));
        }
    }
    return img;
}

/// Largest difference between the CPU and the GPU result (visible pixels).
int difference(const model::Effect& e, const RgbaImage& src, const EffectContext& ctx)
{
    EffectedImage cpu;
    cpu.image = src;
    findVideoProcessor(e.type)->process(cpu, e, ctx);
    EffectedImage gpu;
    gpu.image = src;
    REQUIRE(backend()->process(gpu, e, ctx));
    INFO(e.type << " cpu " << cpu.image.width << "x" << cpu.image.height << " gpu " << gpu.image.width << "x"
                << gpu.image.height);
    REQUIRE(cpu.image.width == gpu.image.width);
    REQUIRE(cpu.image.height == gpu.image.height);
    CHECK(cpu.offsetX == gpu.offsetX);
    CHECK(cpu.offsetY == gpu.offsetY);
    int worst = 0;
    for (std::size_t i = 0; i < cpu.image.pixels.size(); i += 4) {
        worst = std::max(worst, std::abs(cpu.image.pixels[i + 3] - gpu.image.pixels[i + 3]));
        if (cpu.image.pixels[i + 3] > 8 && gpu.image.pixels[i + 3] > 8) {
            for (std::size_t c = 0; c < 3; ++c) {
                worst = std::max(worst, std::abs(cpu.image.pixels[i + c] - gpu.image.pixels[i + c]));
            }
        }
    }
    return worst;
}

model::Effect fx(const char* type, std::initializer_list<std::pair<const char*, double>> values)
{
    model::Effect e = model::makeEffect(*model::findEffectInfo(type));
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

} // namespace

TEST_CASE("GPU effects match the CPU within a few 8-bit steps", "[gpu]")
{
    const BackendScope scope;
    if (!backend()) {
        SKIP("OpenGL 3.3 is not available here");
    }
    INFO(backend()->rendererName().toStdString());
    INFO(backend()->selfTestNotes().join(QStringLiteral("; ")).toStdString());
    // Everything with a GPU plan passed the self-test on this driver.
    CHECK(backend()->enabledEffects() == gpuCapableEffects());
    CHECK(gpuCapableEffects().size() == 10);

    const RgbaImage src = picture(97, 61);
    EffectContext ctx;
    ctx.scaleX = 0.75;
    ctx.scaleY = 0.5;
    ctx.localSeconds = 1.7;
    struct Case {
        const char* type;
        std::initializer_list<std::pair<const char*, double>> values;
    };
    const Case cases[] = {
        {et::kColor, {{"brightness", 20}, {"contrast", 30}, {"gamma", 1.4}, {"red", -30}, {"tint", 40}}},
        {et::kColor, {{"saturation", 0}, {"hue", 90}}},
        {et::kColorTone, {{"hue", -60}, {"brightness", 130}, {"temperature", -50}}},
        {et::kBlur, {{"radius", 12}}},
        {et::kBlur, {{"radius", 30}, {"fixedSize", 1}, {"vertical", 30}, {"quality", 2}}},
        {et::kBlur, {{"radius", 9}, {"quality", 0}}},
        {et::kSharpen, {{"amount", 200}, {"radius", 3}}},
        {et::kSharpen, {{"amount", 100}, {"threshold", 8}}},
        {et::kRadialBlur, {{"strength", 40}}},
        {et::kRadialBlur, {{"strength", 60}, {"center.x", 20}, {"center.y", -10}, {"range", 30}, {"direction", 2},
                           {"quality", 2}, {"mix", 30}}},
        {et::kRaster, {{"amplitude", 15}, {"period", 40}}},
        {et::kRaster, {{"amplitude", 8}, {"direction", 1}, {"deformX", 30}, {"deformY", 80}, {"waveform", 2}}},
        {et::kMosaic, {{"size", 9}}},
        {et::kMosaic, {{"size", 7}, {"horizontal", 250}, {"strength", 60}, {"mix", 20}}},
        {et::kColorShift, {{"offsetR.x", -7.5}, {"offsetB.y", 4.25}}},
        {et::kRgbShift, {{"channels", 1}, {"offset.x", 5}, {"offset.y", -3}}},
        {et::kChannelSplit, {{"distance", 9}, {"green", 0}}},
    };
    for (const Case& c : cases) {
        const model::Effect e = fx(c.type, c.values);
        INFO(c.type);
        CHECK(difference(e, src, ctx) <= 3);
    }
    // Draft quality follows the same rules on both sides.
    EffectContext draft = ctx;
    draft.draft = true;
    CHECK(difference(fx(et::kRadialBlur, {{"strength", 50}}), src, draft) <= 3);
    CHECK(difference(fx(et::kBlur, {{"radius", 10}}), src, draft) <= 3);
}

TEST_CASE("the engine uses the GPU backend and falls back to the CPU", "[gpu]")
{
    const BackendScope scope;
    if (!backend()) {
        SKIP("OpenGL 3.3 is not available here");
    }
    const RgbaImage src = picture(64, 40);
    const std::vector<model::Effect> chain = {fx(et::kBlur, {{"radius", 5}}), fx(et::kInvert, {}),
                                              fx(et::kRadialBlur, {{"strength", 20}})};
    EffectedImage cpu;
    cpu.image = src;
    applyVideoEffects(cpu, chain, {});
    const auto before = backend()->framesProcessed();
    setGpuBackend(backend());
    EffectedImage gpu;
    gpu.image = src;
    applyVideoEffects(gpu, chain, {});
    setGpuBackend(nullptr);
    CHECK(backend()->framesProcessed() == before + 2); // blur and radial blur; invert has no GPU version
    REQUIRE(gpu.image.width == cpu.image.width);
    int worst = 0;
    for (std::size_t i = 0; i < cpu.image.pixels.size(); ++i) {
        worst = std::max(worst, std::abs(cpu.image.pixels[i] - gpu.image.pixels[i]));
    }
    CHECK(worst <= 6); // two GPU effects, each within 3
    // Too large for a texture: the GPU declines, nothing is lost.
    CHECK(backend()->supports(et::kBlur));
    CHECK_FALSE(backend()->supports(et::kInvert));
}
