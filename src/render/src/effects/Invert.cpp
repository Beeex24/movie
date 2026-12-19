#include "BuiltinEffects.h"
#include "ColorMath.h"

namespace destiny::render::builtin {

namespace {

void invertEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const double s = e.value("strength", 100) / 100.0;
    const bool on[3] = {e.value("red", 1) >= 0.5, e.value("green", 1) >= 0.5, e.value("blue", 1) >= 0.5};
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    // One table per channel: v -> v + (255 - 2v) * strength.
    std::uint8_t lut[3][256];
    for (int c = 0; c < 3; ++c) {
        for (int v = 0; v < 256; ++v) {
            lut[c][v] = on[c] ? to8(v + (255.0 - 2.0 * v) * s) : static_cast<std::uint8_t>(v);
        }
    }
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        p[0] = lut[0][p[0]];
        p[1] = lut[1][p[1]];
        p[2] = lut[2][p[2]];
    });
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool invertIdentity(const model::Effect& e)
{
    const bool any = e.value("red", 1) >= 0.5 || e.value("green", 1) >= 0.5 || e.value("blue", 1) >= 0.5;
    return !any || e.value("strength", 100) <= 0.0 || fullyMixed(e);
}

} // namespace

EffectDefinition defineInvert()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kInvert;
    d.info.name = "色反転";
    d.info.description = "色を反転します（ネガのような表現）。チャンネルごとに反転するかを選べます";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        boolParam("red", "赤 (R) を反転", true),
        boolParam("green", "緑 (G) を反転", true),
        boolParam("blue", "青 (B) を反転", true),
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%", "反転の度合い。50% で中間の灰色に近づきます"),
        mixParam(),
    };
    d.video = makeProcessor(&invertEffect, &invertIdentity);
    return d;
}

} // namespace destiny::render::builtin
