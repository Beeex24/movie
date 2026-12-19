#include "BuiltinEffects.h"
#include "GpuPlans.h"

namespace destiny::render::builtin {

namespace {

ColorAdjust adjustmentOf(const model::Effect& e)
{
    ColorAdjust a;
    a.brightness = e.value("brightness", 0);
    a.contrast = e.value("contrast", 0);
    a.saturation = e.value("saturation", 100);
    a.gamma = e.value("gamma", 1);
    a.hue = e.value("hue", 0);
    // Channel levels (+-100 % = x0 .. x2), then white balance.
    const auto wb = whiteBalanceGains(e.value("temperature", 0), e.value("tint", 0));
    const char* keys[3] = {"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        a.gain[c] = (1.0 + e.value(keys[c], 0) / 100.0) * wb[c];
    }
    return a;
}

void colorEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    adjustColor(img.image, adjustmentOf(e));
}

bool colorIdentity(const model::Effect& e)
{
    return adjustmentOf(e).isIdentity();
}

} // namespace

std::optional<GpuPlan> gpuColorCorrection(int w, int h, const model::Effect& e, const EffectContext&)
{
    GpuPlan plan;
    plan.passes.push_back(colorAdjustPass(w, h, adjustmentOf(e)));
    return plan;
}

EffectDefinition defineColorCorrection()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kColor;
    d.info.name = "色調補正";
    d.info.description = "明るさ・コントラスト・彩度・ガンマ・色相・RGB の各チャンネル・色温度・色合いをまとめて調整します";
    d.info.category = model::EffectCategory::Color;
    // New parameters are appended with neutral defaults, so projects saved
    // before 0.12.0 look exactly the same (version stays 1).
    d.info.params = {
        numberParam("brightness", "明るさ", -100, 100, 0, 1, 0, "", "全体を明るく（＋）・暗く（−）します"),
        numberParam("contrast", "コントラスト", -100, 100, 0, 1, 0, "", "明暗の差を強く（＋）・弱く（−）します"),
        numberParam("saturation", "彩度", 0, 200, 100, 1, 0, "%", "0% で白黒、200% で鮮やかになります"),
        numberParam("gamma", "ガンマ", 0.1, 4.0, 1.0, 0.05, 2, "", "1 より大きいと中間の明るさが明るくなります"),
        numberParam("hue", "色相", -180, 180, 0, 1, 0, "°", "色を色相環に沿って回します（明るさは保ちます）"),
        numberParam("red", "赤 (R)", -100, 100, 0, 1, 0, "%", "赤の成分を強く（＋）・弱く（−）します。−100% で赤がなくなります"),
        numberParam("green", "緑 (G)", -100, 100, 0, 1, 0, "%", "緑の成分を強く（＋）・弱く（−）します"),
        numberParam("blue", "青 (B)", -100, 100, 0, 1, 0, "%", "青の成分を強く（＋）・弱く（−）します"),
        numberParam("temperature", "色温度", -100, 100, 0, 1, 0, "", "＋で暖かい色（オレンジ寄り）、−で冷たい色（青寄り）にします"),
        numberParam("tint", "色合い", -100, 100, 0, 1, 0, "", "＋でマゼンタ寄り、−で緑寄りにします"),
    };
    d.video = makeProcessor(&colorEffect, &colorIdentity);
    d.gpu = &gpuColorCorrection;
    return d;
}

} // namespace destiny::render::builtin
