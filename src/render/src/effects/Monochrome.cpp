#include "BuiltinEffects.h"
#include "ColorMath.h"

namespace destiny::render::builtin {

namespace {

void monochromeEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const Rgb c = rgbOf(e.value("color"));
    const double s = e.value("strength", 100) / 100.0;
    const bool keepLuma = e.value("preserveLuminance", 1) >= 0.5;
    const double yc = luma709(c.r, c.g, c.b);
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        const double y = luma709(p[0], p[1], p[2]);
        // Target colour: the chosen colour moved to this pixel's luminance,
        // or the chosen colour as it is.
        const double tr = keepLuma ? c.r + (y - yc) : c.r;
        const double tg = keepLuma ? c.g + (y - yc) : c.g;
        const double tb = keepLuma ? c.b + (y - yc) : c.b;
        // Strength: 0 % = grey (the pixel's luminance), 100 % = the colour.
        p[0] = to8(y + (tr - y) * s);
        p[1] = to8(y + (tg - y) * s);
        p[2] = to8(y + (tb - y) * s);
    });
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool monochromeIdentity(const model::Effect& e)
{
    return fullyMixed(e);
}

} // namespace

EffectDefinition defineMonochrome()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kMonochrome;
    d.info.name = "単色化";
    d.info.description = "画像を指定した色の濃淡（セピア調など）に変えます";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        colorParam("color", "色", 0xB08C64FFu, "単色化の色。既定はセピア調"),
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%", "0% で白黒、100% で指定した色になります"),
        boolParam("preserveLuminance", "輝度を保持", true,
                  "オン：元の明るさを保ち、濃淡を残します。オフ：明るさに関係なく指定した色で塗ります"),
        mixParam(),
    };
    d.video = makeProcessor(&monochromeEffect, &monochromeIdentity);
    return d;
}

} // namespace destiny::render::builtin
