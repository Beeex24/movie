#include "BuiltinEffects.h"
#include "GpuPlans.h"

namespace destiny::render::builtin {

namespace {

ColorAdjust adjustmentOf(const model::Effect& e)
{
    // Overall impression: brightness is a multiplier here (keeps black
    // black), unlike the additive brightness of 色調補正.
    ColorAdjust a;
    a.hue = e.value("hue", 0);
    a.saturation = e.value("saturation", 100);
    const double level = e.value("brightness", 100) / 100.0;
    const auto wb = whiteBalanceGains(e.value("temperature", 0), e.value("tint", 0));
    for (std::size_t c = 0; c < 3; ++c) {
        a.gain[c] = level * wb[c];
    }
    return a;
}

void toneEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    adjustColor(img.image, adjustmentOf(e));
}

bool toneIdentity(const model::Effect& e)
{
    return adjustmentOf(e).isIdentity();
}

} // namespace

std::optional<GpuPlan> gpuColorTone(int w, int h, const model::Effect& e, const EffectContext&)
{
    GpuPlan plan;
    plan.passes.push_back(colorAdjustPass(w, h, adjustmentOf(e)));
    return plan;
}

EffectDefinition defineColorTone()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kColorTone;
    d.info.name = "色調変更";
    d.info.description = "色相・彩度・明るさ・色温度・色合いで、画面全体の色の印象を変えます。明るさは掛け算なので黒は黒のままです";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        numberParam("hue", "色相", -180, 180, 0, 1, 0, "°", "色を色相環に沿って回します"),
        numberParam("saturation", "彩度", 0, 200, 100, 1, 0, "%", "0% で白黒、200% で鮮やかになります"),
        numberParam("brightness", "明るさ", 0, 200, 100, 1, 0, "%", "明るさを掛け算で変えます（100% で変化なし）"),
        numberParam("temperature", "色温度", -100, 100, 0, 1, 0, "", "＋で暖かい色、−で冷たい色にします"),
        numberParam("tint", "色合い", -100, 100, 0, 1, 0, "", "＋でマゼンタ寄り、−で緑寄りにします"),
    };
    d.video = makeProcessor(&toneEffect, &toneIdentity);
    d.gpu = &gpuColorTone;
    return d;
}

} // namespace destiny::render::builtin
