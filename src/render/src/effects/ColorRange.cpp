#include "BuiltinEffects.h"
#include "ColorMath.h"

namespace destiny::render::builtin {

namespace {

void colorRangeEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const Rgb tc = rgbOf(e.value("targetColor"));
    const Rgb cc = rgbOf(e.value("convertColor"));
    const Hsv t = toHsv(tc.r, tc.g, tc.b);
    const Hsv c = toHsv(cc.r, cc.g, cc.b);
    const double hueRange = e.value("hueRange", 25);
    const double tolerance = e.value("tolerance", 60) / 100.0;
    const double smooth = e.value("smoothness", 30) / 100.0;
    const double strength = e.value("strength", 100) / 100.0;
    const double hueSoft = smooth * 60.0; // degrees of soft edge
    const double svSoft = smooth * 0.3;   // saturation/value soft edge
    const bool targetHasHue = t.s >= 0.05; // grey targets are matched by saturation and value only
    const double hueShift = c.h - t.h;
    const double satScale = t.s > 0.01 ? c.s / t.s : 1.0;
    const double valScale = t.v > 0.01 ? c.v / t.v : 1.0;

    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        const Hsv px = toHsv(p[0], p[1], p[2]);
        double w = softInside(std::max(std::abs(px.s - t.s), std::abs(px.v - t.v)), tolerance, svSoft);
        if (targetHasHue && w > 0.0) {
            w *= softInside(hueDistance(px.h, t.h), hueRange, hueSoft);
            // The hue of nearly grey pixels is noise: fade them out.
            w *= softInside(0.08 - px.s, 0.0, 0.06);
        }
        w *= strength;
        if (w <= 0.0) {
            return;
        }
        Hsv out = px;
        out.h = px.h + hueShift;
        out.s = targetHasHue ? px.s * satScale : c.s;
        out.v = px.v * valScale;
        const Rgb conv = fromHsv(out);
        p[0] = to8(p[0] + (conv.r - p[0]) * w);
        p[1] = to8(p[1] + (conv.g - p[1]) * w);
        p[2] = to8(p[2] + (conv.b - p[2]) * w);
    });
}

bool colorRangeIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || e.value("targetColor") == e.value("convertColor");
}

} // namespace

EffectDefinition defineColorRange()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kColorRange;
    d.info.name = "特定色域変換";
    d.info.description = "指定した色に近い部分だけを、別の色に変えます（例：赤い服を青に）。濃淡はそのまま残ります";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        colorParam("targetColor", "対象の色", 0xFF0000FFu, "変えたい色"),
        numberParam("hueRange", "色域の範囲", 0, 180, 25, 1, 0, "°", "対象の色から色相がこの角度以内の色を変えます"),
        numberParam("tolerance", "許容範囲", 0, 100, 60, 1, 0, "%", "鮮やかさ・明るさがどれだけ違っても対象にするか"),
        colorParam("convertColor", "変換後の色", 0x0060FFFFu, "対象の色をこの色に変えます（濃淡は保ちます）"),
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%", "変換の度合い"),
        numberParam("smoothness", "境界の滑らかさ", 0, 100, 30, 1, 0, "%", "範囲の端で、変換を徐々に弱めます"),
    };
    d.video = makeProcessor(&colorRangeEffect, &colorRangeIdentity);
    return d;
}

} // namespace destiny::render::builtin
