#include "LightCommon.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

/// Blurs the light (growing the canvas) and pads the base to match.
void spread(EffectedImage& img, RgbaImage& light, double radiusX, double radiusY)
{
    int padX = 0;
    int padY = 0;
    blurImage(light, radiusX, radiusY, true, &padX, &padY);
    img.image = padImage(img.image, padX, padY); // symmetric: the centre stays
}

void glowEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 20);
    RgbaImage light = brightPart(img.image, e.value("threshold", 60) * 2.55,
                                 static_cast<std::uint32_t>(e.value("color", static_cast<double>(0xFFFFFFFFu))), false);
    const bool mixed = e.value("mix", 0) > 0;
    spread(img, light, r * ctx.scaleX, r * ctx.scaleY);
    if (light.width != img.image.width || light.height != img.image.height) {
        return; // blur refused (too large)
    }
    const RgbaImage original = mixed ? img.image : RgbaImage();
    addLight(img.image, light, e.value("strength", 100) / 100.0);
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool glowIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || fullyMixed(e);
}

void emissionEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("range", 30);
    const RgbaImage source = brightPart(img.image, e.value("threshold", 0) * 2.55,
                                        static_cast<std::uint32_t>(e.value("color", static_cast<double>(0xFFE8A0FFu))), true);
    // A wide soft halo plus a tighter bright core.
    RgbaImage wide = source;
    int padX = 0;
    int padY = 0;
    blurImage(wide, r * ctx.scaleX, r * ctx.scaleY, true, &padX, &padY);
    img.image = padImage(img.image, padX, padY);
    const double k = e.value("strength", 100) / 100.0;
    if (wide.width != img.image.width || wide.height != img.image.height) {
        return;
    }
    addLight(img.image, wide, k);
    if (!ctx.draft) { // light preview: the wide halo only
        RgbaImage core = padImage(source, padX, padY);
        blurImage(core, r * 0.25 * ctx.scaleX, r * 0.25 * ctx.scaleY, false);
        addLight(img.image, core, k * 0.6);
    }
}

bool emissionIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0;
}

} // namespace

EffectDefinition defineGlow()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kGlow;
    d.info.name = "グロー";
    d.info.description = "明るい部分から光があふれ出るようにします（それぞれの色のまま光ります）。光の分だけ画像が広がります";
    d.info.category = model::EffectCategory::Light;
    d.info.params = {
        numberParam("strength", "強度", 0, 500, 100, 5, 0, "%", "光の強さ"),
        numberParam("radius", "半径", 0, 500, 20, 1, 1, "px", "光が広がる距離"),
        colorParam("color", "色", 0xFFFFFFFFu, "光の色に掛ける色。白で元の色のまま光ります"),
        numberParam("threshold", "閾値", 0, 100, 60, 1, 0, "%", "これより明るい部分だけが光ります（0% ですべて）"),
        mixParam(),
    };
    d.video = makeProcessor(&glowEffect, &glowIdentity);
    return d;
}

EffectDefinition defineEmission()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kEmission;
    d.info.name = "発光";
    d.info.description = "オブジェクトが指定した色で光り、周りに光の輪ができます（文字や図形の後光・ネオン風）";
    d.info.category = model::EffectCategory::Light;
    d.info.params = {
        numberParam("strength", "発光強度", 0, 500, 100, 5, 0, "%", "光の強さ"),
        colorParam("color", "色", 0xFFE8A0FFu, "光の色"),
        numberParam("threshold", "閾値", 0, 100, 0, 1, 0, "%", "これより明るい部分だけが光ります（0% でオブジェクト全体）"),
        numberParam("range", "発光範囲", 0, 1000, 30, 1, 0, "px", "光の輪の広さ"),
    };
    d.video = makeProcessor(&emissionEffect, &emissionIdentity);
    return d;
}

} // namespace destiny::render::builtin
