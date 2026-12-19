#include "BuiltinEffects.h"
#include "GpuPlans.h"

namespace destiny::render::builtin {

namespace {

void sharpenEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 2);
    sharpenImage(img.image, e.value("amount", 100) / 100.0, r * ctx.scaleX, r * ctx.scaleY,
                 e.value("threshold", 0) * 2.55);
}

bool sharpenIdentity(const model::Effect& e)
{
    return e.value("amount", 100) <= 0.0;
}

} // namespace

std::optional<GpuPlan> gpuSharpen(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    // Blur (edges extended, size kept), then the unsharp mask against the
    // input with the same 8-bit rounding of the blurred picture as the CPU.
    const double r = e.value("radius", 2);
    const auto bx = boxRadiiForBlur(r * ctx.scaleX, 3);
    const auto by = boxRadiiForBlur(r * ctx.scaleY, 3);
    GpuPlan plan;
    plan.passes.push_back(padPass(w, h, 0, 0));
    for (int b : bx) {
        if (b > 0) {
            plan.passes.push_back(boxPass(w, h, b, true, true));
        }
    }
    for (int b : by) {
        if (b > 0) {
            plan.passes.push_back(boxPass(w, h, b, false, true));
        }
    }
    GpuPass last;
    last.width = w;
    last.height = h;
    last.shader = R"(
uniform float amount;
uniform float threshold;
vec3 straight8(vec4 p) {
    if (p.a * 255.0 < 0.5) return vec3(0.0);
    return clamp(floor(p.rgb / p.a * 255.0 + 0.5), 0.0, 255.0);
}
float luma(vec3 c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }
vec4 effect() {
    ivec2 at = outPixel();
    vec4 src = inputAt(at);
    vec3 v = straight8(src);
    vec3 b = straight8(prevAt(at));
    if (threshold > 0.0 && abs(luma(v) - luma(b)) < threshold) return src;
    vec3 o = clamp(floor(clamp(v + amount * (v - b), 0.0, 255.0) + 0.5), 0.0, 255.0) / 255.0;
    return vec4(o * src.a, src.a);
}
)";
    last.floats.emplace_back("amount", std::vector<float>{static_cast<float>(e.value("amount", 100) / 100.0)});
    last.floats.emplace_back("threshold", std::vector<float>{static_cast<float>(e.value("threshold", 0) * 2.55)});
    plan.passes.push_back(std::move(last));
    return plan;
}

EffectDefinition defineSharpen()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kSharpen;
    d.info.name = "シャープ";
    d.info.description = "輪郭をくっきりさせます（アンシャープマスク）";
    d.info.category = model::EffectCategory::Blur;
    d.info.params = {
        numberParam("amount", "強度", 0, 500, 100, 5, 0, "%", "効果の強さ"),
        numberParam("radius", "半径", 0.5, 50, 2, 0.5, 1, "px", "輪郭として扱う幅"),
        numberParam("threshold", "閾値", 0, 100, 0, 1, 0, "%",
                    "明るさの差がこれより小さい部分（肌・ノイズなど）はシャープにしません"),
    };
    d.video = makeProcessor(&sharpenEffect, &sharpenIdentity);
    d.gpu = &gpuSharpen;
    return d;
}

} // namespace destiny::render::builtin
