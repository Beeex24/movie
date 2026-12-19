#include "BuiltinEffects.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

void fadeEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double in = e.value("fadeIn", 0);
    const double out = e.value("fadeOut", 0);
    double f = 1.0;
    if (in > 0) {
        f = std::min(f, std::clamp(ctx.localSeconds / in, 0.0, 1.0));
    }
    if (out > 0) {
        f = std::min(f, std::clamp(ctx.remainingSeconds / out, 0.0, 1.0));
    }
    if (f >= 1.0) {
        return;
    }
    const int k = static_cast<int>(std::lround(f * 256.0));
    for (std::size_t i = 3; i < img.image.pixels.size(); i += 4) {
        img.image.pixels[i] = static_cast<std::uint8_t>((img.image.pixels[i] * k + 128) >> 8);
    }
}

} // namespace

EffectDefinition defineFade()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kFade;
    d.info.name = "フェード";
    d.info.description = "クリップの始まりと終わりで、だんだん現れる・消えるようにします";
    d.info.category = model::EffectCategory::Staging;
    d.info.params = {
        numberParam("fadeIn", "イン", 0, 60, 0.5, 0.1, 2, "秒", "始まりから完全に表示されるまでの時間"),
        numberParam("fadeOut", "アウト", 0, 60, 0.5, 0.1, 2, "秒", "消え始めてから終わりまでの時間"),
    };
    d.video = makeProcessor(&fadeEffect);
    return d;
}

} // namespace destiny::render::builtin
