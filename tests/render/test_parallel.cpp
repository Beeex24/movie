#include "destiny/render/Effects.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>
#include <vector>

using namespace destiny;
using namespace destiny::render;

namespace {

RgbaImage noise(int w, int h, unsigned seed)
{
    RgbaImage img(w, h);
    unsigned x = seed;
    for (auto& p : img.pixels) {
        x = x * 1664525u + 1013904223u;
        p = static_cast<std::uint8_t>(x >> 24);
    }
    return img;
}

RgbaImage everything(const RgbaImage& src)
{
    auto fx = [](const char* type, std::initializer_list<std::pair<const char*, double>> values) {
        model::Effect e = model::makeEffect(*model::findEffectInfo(type));
        for (const auto& [k, v] : values) {
            e.params[k] = v;
        }
        return e;
    };
    EffectedImage img;
    img.image = src;
    applyVideoEffects(img,
                      {fx(model::effect_type::kColor, {{"saturation", 140}, {"hue", 30}, {"gamma", 1.3}}),
                       fx(model::effect_type::kBlur, {{"radius", 13}}), fx(model::effect_type::kSharpen, {}),
                       fx(model::effect_type::kRotate, {{"angle", 23}}), fx(model::effect_type::kScale, {{"scale", 77}})},
                      {});
    RgbaImage canvas(400, 300, 10, 20, 30, 255);
    compositeTransformed(canvas, img.image, 200, 150, 11, 0.8);
    compositeLayer(canvas, src, {5, 7, src.width, src.height}, 0.5);
    return canvas;
}

} // namespace

TEST_CASE("parallelFor covers the range exactly once, also from several threads", "[parallel]")
{
    for (int count : {0, 1, 7, 100, 1000, 12345}) {
        std::vector<std::atomic<int>> hits(static_cast<std::size_t>(count));
        parallelFor(count, 3, [&](int b, int e) {
            for (int i = b; i < e; ++i) {
                hits[static_cast<std::size_t>(i)]++;
            }
        });
        for (auto& h : hits) {
            CHECK(h.load() == 1);
        }
    }
    std::atomic<long> total{0};
    auto work = [&] {
        for (int r = 0; r < 50; ++r) {
            parallelFor(1000, 10, [&](int b, int e) {
                // Nested calls run serially instead of deadlocking.
                parallelFor(e - b, 1, [&](int b2, int e2) { total += e2 - b2; });
            });
        }
    };
    std::thread t1(work);
    std::thread t2(work);
    work();
    t1.join();
    t2.join();
    CHECK(total == 3L * 50 * 1000);
}

TEST_CASE("results do not depend on the number of threads", "[parallel]")
{
    const RgbaImage src = noise(231, 157, 7);
    setMaxRenderThreads(1);
    const RgbaImage serial = everything(src);
    setMaxRenderThreads(0);
    const RgbaImage parallel = everything(src);
    CHECK(serial.pixels == parallel.pixels);
    CHECK(maxRenderThreads() >= 1);
}
