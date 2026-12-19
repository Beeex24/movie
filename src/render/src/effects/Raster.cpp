#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "GpuPlans.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

/// Wave value in -1..1 for a position in cycles.
double wave(int shape, double cycles)
{
    const double f = cycles - std::floor(cycles); // 0..1
    switch (shape) {
    case 1: return 1.0 - 4.0 * std::abs(std::fmod(f + 0.25, 1.0) - 0.5); // triangle
    case 2: return 2.0 * std::fmod(f + 0.5, 1.0) - 1.0;                  // sawtooth
    case 3: return f < 0.5 ? 1.0 : -1.0;                                  // square
    default: return std::sin(2.0 * kPi * f);                              // sine
    }
}

struct Wave {
    double ax = 0; ///< displacement amplitude along x / y, image pixels
    double ay = 0;
    double period = 1; ///< wavelength along the wave axis, image pixels
    double phase = 0;  ///< cycles (includes the animation)
    int shape = 0;
    bool columns = false; ///< the wave runs along x (columns move) instead of y (rows move)
};

Wave waveOf(const model::Effect& e, const EffectContext& ctx)
{
    Wave w;
    const double a = e.value("amplitude", 20) * e.value("strength", 100) / 100.0;
    w.ax = a * e.value("deformX", 100) / 100.0 * ctx.scaleX;
    w.ay = a * e.value("deformY", 0) / 100.0 * ctx.scaleY;
    w.columns = static_cast<int>(e.value("direction", 0)) == 1;
    w.period = std::max(1e-3, e.value("period", 100) * (w.columns ? ctx.scaleX : ctx.scaleY));
    // Speed in cycles per second: the wave travels over time (same at any frame rate).
    w.phase = e.value("phase", 0) / 360.0 + e.value("speed", 1) * ctx.localSeconds;
    w.shape = static_cast<int>(e.value("waveform", 0));
    return w;
}

void rasterEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const Wave w = waveOf(e, ctx);
    const int padX = static_cast<int>(std::ceil(std::abs(w.ax) - 1e-9));
    const int padY = static_cast<int>(std::ceil(std::abs(w.ay) - 1e-9));
    const int ow = img.image.width + 2 * padX;
    const int oh = img.image.height + 2 * padY;
    if (ow > kMaxSide || oh > kMaxSide || img.image.empty()) {
        return;
    }
    const PremulImage src = PremulImage::from(img.image);
    PremulImage out;
    out.width = ow;
    out.height = oh;
    out.v.assign(static_cast<std::size_t>(ow) * static_cast<std::size_t>(oh) * 4, 0.0f);
    // The wave depends on the row (or column) only: one value per line.
    const int lines = w.columns ? ow : oh;
    std::vector<double> d(static_cast<std::size_t>(lines));
    for (int i = 0; i < lines; ++i) {
        const double u = i - (w.columns ? padX : padY) + 0.5; // position in the source
        d[static_cast<std::size_t>(i)] = wave(w.shape, u / w.period + w.phase);
    }
    parallelFor(oh, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < ow; ++x) {
                const double k = d[static_cast<std::size_t>(w.columns ? x : y)];
                // Output pixel shows the source shifted by the wave.
                const double sx = x - padX + 0.5 - w.ax * k;
                const double sy = y - padY + 0.5 - w.ay * k;
                src.sample(sx, sy, false, out.at(x, y));
            }
        }
    });
    img.image = out.toRgba();
}

bool rasterIdentity(const model::Effect& e)
{
    const double a = e.value("amplitude", 20) * e.value("strength", 100);
    return a == 0.0 || (e.value("deformX", 100) == 0.0 && e.value("deformY", 0) == 0.0);
}

} // namespace

std::optional<GpuPlan> gpuRaster(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    const Wave wv = waveOf(e, ctx);
    const int padX = static_cast<int>(std::ceil(std::abs(wv.ax) - 1e-9));
    const int padY = static_cast<int>(std::ceil(std::abs(wv.ay) - 1e-9));
    if (w + 2 * padX > kMaxSide || h + 2 * padY > kMaxSide) {
        return std::nullopt;
    }
    GpuPass p;
    p.width = w + 2 * padX;
    p.height = h + 2 * padY;
    p.shader = R"(
uniform vec2 amp;
uniform float period;
uniform float phase;
uniform int shape;
uniform int columns;
uniform ivec2 pad;
float wave(float cycles) {
    float f = cycles - floor(cycles);
    if (shape == 1) return 1.0 - 4.0 * abs(mod(f + 0.25, 1.0) - 0.5);
    if (shape == 2) return 2.0 * mod(f + 0.5, 1.0) - 1.0;
    if (shape == 3) return f < 0.5 ? 1.0 : -1.0;
    return sin(6.283185307179586 * f);
}
vec4 effect() {
    ivec2 at = outPixel();
    float u = float(columns == 1 ? at.x - pad.x : at.y - pad.y) + 0.5;
    float k = wave(u / period + phase);
    return inputBilinear(vec2(at - pad) + 0.5 - amp * k);
}
)";
    p.floats.emplace_back("amp", std::vector<float>{static_cast<float>(wv.ax), static_cast<float>(wv.ay)});
    p.floats.emplace_back("period", std::vector<float>{static_cast<float>(wv.period)});
    // Only the fraction matters (periodic); keeps float precision for long clips.
    p.floats.emplace_back("phase", std::vector<float>{static_cast<float>(wv.phase - std::floor(wv.phase))});
    p.ints.emplace_back("shape", std::vector<int>{wv.shape});
    p.ints.emplace_back("columns", std::vector<int>{wv.columns ? 1 : 0});
    p.ints.emplace_back("pad", std::vector<int>{padX, padY});
    GpuPlan plan;
    plan.passes.push_back(std::move(p));
    return plan;
}

EffectDefinition defineRaster()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kRaster;
    d.info.name = "ラスター";
    d.info.description = "画面を波のように周期的にゆがめます（陽炎・水面・ブラウン管風）。速度を設定すると時間とともに波が流れます";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        numberParam("amplitude", "振幅", 0, 2000, 20, 1, 1, "px", "ゆれの大きさ（オブジェクトの拡大率 1 のときの画素）"),
        numberParam("period", "周期", 2, 4000, 100, 1, 0, "px", "波 1 つ分の長さ"),
        numberParam("phase", "位相", -360, 360, 0, 1, 0, "°", "波の始まりの位置"),
        choiceParam("direction", "方向", {"行ごとにずらす（横ラスター）", "列ごとにずらす（縦ラスター）"}, 0,
                    "波が並ぶ向き。行ごと：横の行ごとにずれ方が変わります。列ごと：縦の列ごとに変わります"),
        numberParam("deformX", "X方向の変形", -200, 200, 100, 1, 0, "%", "横へのずれ（振幅に掛ける割合）"),
        numberParam("deformY", "Y方向の変形", -200, 200, 0, 1, 0, "%", "縦へのずれ（振幅に掛ける割合）。縦ラスターでは 100% にします"),
        choiceParam("waveform", "波形の種類", {"サイン", "三角", "ノコギリ", "矩形"}, 0, "波の形"),
        numberParam("strength", "変形強度", 0, 200, 100, 1, 0, "%", "振幅に掛ける倍率"),
        numberParam("speed", "変形速度", -20, 20, 1, 0.1, 1, "周/秒", "1 秒に波が流れる数。0 で止まった波になります"),
    };
    d.video = makeProcessor(&rasterEffect, &rasterIdentity);
    d.gpu = &gpuRaster;
    return d;
}

} // namespace destiny::render::builtin
