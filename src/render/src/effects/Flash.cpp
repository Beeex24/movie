#include "BuiltinEffects.h"
#include "ColorMath.h"

namespace destiny::render::builtin {

namespace {

/// Flash level 0..1 at a time: full during the hold, then a linear fade.
double flashLevel(const model::Effect& e, double localSeconds)
{
    const double t = localSeconds - e.value("start", 0);
    const double hold = e.value("hold", 0.1);
    const double fade = e.value("fade", 0.5);
    if (t < 0.0) {
        return 0.0;
    }
    if (t < hold) {
        return 1.0;
    }
    if (fade <= 0.0) {
        return 0.0;
    }
    return std::max(0.0, 1.0 - (t - hold) / fade);
}

void flashEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double k = flashLevel(e, ctx.localSeconds) * e.value("strength", 100) / 100.0;
    if (k <= 0.0) {
        return;
    }
    const Rgb c = rgbOf(e.value("color", static_cast<double>(0xFFFFFFFFu)));
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        p[0] = to8(p[0] + (c.r - p[0]) * k);
        p[1] = to8(p[1] + (c.g - p[1]) * k);
        p[2] = to8(p[2] + (c.b - p[2]) * k);
    });
}

bool flashIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0;
}

} // namespace

EffectDefinition defineFlash()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kFlash;
    d.info.name = "フラッシュ";
    d.info.description = "開始時刻に画面を指定した色で光らせ、表示時間の後にフェードして元に戻します";
    d.info.category = model::EffectCategory::Light;
    d.info.params = {
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%", "光った瞬間に色へ近づける度合い"),
        colorParam("color", "色", 0xFFFFFFFFu, "フラッシュの色"),
        numberParam("fade", "フェード時間", 0, 30, 0.5, 0.05, 2, "秒", "光った後、元に戻るまでの時間"),
        numberParam("hold", "表示時間", 0, 30, 0.1, 0.05, 2, "秒", "完全に光ったままの時間"),
        numberParam("start", "開始時刻", 0, 3600, 0, 0.05, 2, "秒", "オブジェクトの先頭から何秒後に光るか", model::ParamUi::SpinBox),
    };
    d.video = makeProcessor(&flashEffect, &flashIdentity);
    return d;
}

} // namespace destiny::render::builtin
