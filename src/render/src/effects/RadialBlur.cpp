#include "BlurKernels.h"
#include "BuiltinEffects.h"
#include "GpuPlans.h"

#include <algorithm>

namespace destiny::render::builtin {

namespace {

constexpr int kPasses[3] = {1, 2, 3};

void radialEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    PremulImage p = PremulImage::from(img.image);
    // Centre: relative to the image centre, in object pixels.
    const double cx = img.image.width / 2.0 + e.value("center.x") * ctx.scaleX;
    const double cy = img.image.height / 2.0 + e.value("center.y") * ctx.scaleY;
    const double inner = e.value("range", 0) * (ctx.scaleX + ctx.scaleY) / 2.0;
    const int q = std::clamp(static_cast<int>(e.value("quality", 1)), 0, 2);
    int samples = static_cast<int>(e.value("samples", 16));
    int passes = kPasses[q];
    if (ctx.draft) { // light preview: one pass, half the samples
        passes = 1;
        samples = std::max(4, samples / 2);
    }
    radialBlur(p, cx, cy, e.value("strength", 30) / 100.0, inner, smearModeFromChoice(e.value("direction", 0)),
               samples, passes);
    img.image = p.toRgba();
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool radialIdentity(const model::Effect& e)
{
    return e.value("strength", 30) <= 0.0 || fullyMixed(e);
}

} // namespace

std::optional<GpuPlan> gpuRadialBlur(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    // radialBlur() pass by pass: the same centre, streak lengths, adaptive
    // sample counts and fade-in near the centre.
    const double cx = w / 2.0 + e.value("center.x") * ctx.scaleX;
    const double cy = h / 2.0 + e.value("center.y") * ctx.scaleY;
    const double inner = e.value("range", 0) * (ctx.scaleX + ctx.scaleY) / 2.0;
    const int q = std::clamp(static_cast<int>(e.value("quality", 1)), 0, 2);
    int samples = static_cast<int>(e.value("samples", 16));
    int passes = kPasses[q];
    if (ctx.draft) {
        passes = 1;
        samples = std::max(4, samples / 2);
    }
    samples = std::clamp(samples, 2, 256);
    passes = std::clamp(passes, 1, 4);
    double t0 = 0;
    double t1 = 0;
    switch (smearModeFromChoice(e.value("direction", 0))) {
    case SmearMode::Both: t0 = -0.5; t1 = 0.5; break;
    case SmearMode::Forward: t0 = -1.0; t1 = 0.0; break;
    case SmearMode::Backward: t0 = 0.0; t1 = 1.0; break;
    }
    GpuPlan plan;
    plan.passes.push_back(padPass(w, h, 0, 0));
    double s = e.value("strength", 30) / 100.0;
    for (int pass = 0; pass < passes; ++pass) {
        GpuPass p;
        p.width = w;
        p.height = h;
        p.shader = R"(
uniform vec2 c;
uniform float k0;
uniform float a0;
uniform float span;
uniform int samples;
uniform float inner;
vec4 effect() {
    ivec2 at = outPixel();
    vec2 d = vec2(at) + 0.5 - c;
    float k = k0;
    if (inner > 0.0) {
        float r = min(1.0, length(d) / inner);
        k *= r * r * (3.0 - 2.0 * r);
    }
    if (k <= 0.0) return prevAt(at);
    float streak = k * span * length(d);
    int n = clamp(int(ceil(streak)) + 1, 2, samples);
    float nstep = 1.0 / float(n - 1);
    vec4 acc = vec4(0.0);
    for (int i = 0; i < n; ++i) {
        float f = 1.0 + k * (a0 + span * float(i) * nstep);
        acc += prevBilinear(c + d * f);
    }
    return acc / float(n);
}
)";
        p.floats.emplace_back("c", std::vector<float>{static_cast<float>(cx), static_cast<float>(cy)});
        p.floats.emplace_back("k0", std::vector<float>{static_cast<float>(s)});
        p.floats.emplace_back("a0", std::vector<float>{static_cast<float>(t0)});
        p.floats.emplace_back("span", std::vector<float>{static_cast<float>(t1 - t0)});
        p.floats.emplace_back("inner", std::vector<float>{static_cast<float>(inner)});
        p.ints.emplace_back("samples", std::vector<int>{samples});
        plan.passes.push_back(std::move(p));
        s /= samples;
        t0 = -0.5;
        t1 = 0.5;
        if (s < 1e-4) {
            break;
        }
    }
    if (e.value("mix", 0) > 0) {
        plan.passes.push_back(mixPass(w, h, e.value("mix", 0) / 100.0));
    }
    return plan;
}

EffectDefinition defineRadialBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kRadialBlur;
    d.info.name = "放射ブラー";
    d.info.description = "中心点から放射状にぼかします（ズームしたような表現）。中心はプレビュー上でドラッグして動かせます";
    d.info.category = model::EffectCategory::Blur;
    auto center = pointParam("center", "中心", -4000, 4000, 0, 0,
                             "ぼかしの中心（オブジェクトの中心からの位置）。プレビューの十字の印をドラッグしても変えられます");
    center.previewHandle = true;
    d.info.params = {
        numberParam("strength", "強度", 0, 100, 30, 1, 0, "%", "中心からの距離に対する、ぼかしの長さの割合"),
        center,
        numberParam("range", "ブラー範囲", 0, 4000, 0, 1, 0, "px",
                    "中心からこの距離までは、ぼかしを徐々に弱めます（中心付近をくっきり残す）。0 で無効"),
        choiceParam("direction", "ブラー方向", {"外側へ（ズーム）", "内側へ", "両方向"}, 0, "ぼかしを伸ばす向き"),
        intParam("samples", "サンプル数", 2, 64, 16, "1 回の処理で読む点の数。多いほどなめらかで遅くなります"),
        choiceParam("quality", "品質", {"速い", "標準", "高い"}, 1, "処理の繰り返し回数（1・2・3 回）。高いほど筋が目立たなくなります"),
        mixParam(),
    };
    d.video = makeProcessor(&radialEffect, &radialIdentity);
    d.gpu = &gpuRadialBlur;
    return d;
}

} // namespace destiny::render::builtin
