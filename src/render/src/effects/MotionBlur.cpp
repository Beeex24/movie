#include "BlurKernels.h"
#include "BuiltinEffects.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

/// Smears along (dx, dy) image pixels, growing the image evenly so nothing is cut.
void smear(EffectedImage& img, const model::Effect& e, double dx, double dy, bool draft)
{
    const SmearMode mode = smearModeFromChoice(e.value("direction", 0));
    const double reach = mode == SmearMode::Both ? 0.5 : 1.0;
    const int padX = static_cast<int>(std::ceil(std::abs(dx) * reach - 1e-9));
    const int padY = static_cast<int>(std::ceil(std::abs(dy) * reach - 1e-9));
    if (img.image.width + 2 * padX > kMaxSide || img.image.height + 2 * padY > kMaxSide) {
        return;
    }
    const bool mixed = e.value("mix", 0) > 0;
    PremulImage p = PremulImage::from(img.image, padX, padY);
    lineBlur(p, dx, dy, mode, static_cast<int>(e.value("samples", 16)), draft ? 1 : 2);
    const RgbaImage original = mixed ? padImage(img.image, padX, padY) : RgbaImage();
    img.image = p.toRgba();
    if (mixed) {
        applyMix(img, original, e);
    }
}

void motionEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double len = e.value("length", 30);
    const double a = e.value("angle", 0) * kPi / 180.0;
    smear(img, e, len * std::cos(a) * ctx.scaleX, len * std::sin(a) * ctx.scaleY, ctx.draft);
}

bool motionIdentity(const model::Effect& e)
{
    return e.value("length", 30) <= 0.0 || fullyMixed(e);
}

void directionalEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double k = e.value("strength", 100) / 100.0;
    smear(img, e, e.value("vector.x") * k * ctx.scaleX, e.value("vector.y") * k * ctx.scaleY, ctx.draft);
}

bool directionalIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || (e.value("vector.x") == 0.0 && e.value("vector.y") == 0.0);
}

model::EffectParamInfo directionParam()
{
    return choiceParam("direction", "方向", {"両側", "前方へ", "後方へ"}, 0,
                       "両側：前後に均等に伸ばす。前方へ：進む向きに伸ばす。後方へ：残像のように後ろへ伸ばす");
}

} // namespace

EffectDefinition defineMotionBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kMotionBlur;
    d.info.name = "モーションブラー";
    d.info.description = "指定した角度の方向に沿ってぼかし、動いているように見せます。ぼかした分だけ画像が広がります";
    d.info.category = model::EffectCategory::Blur;
    d.info.params = {
        numberParam("length", "強度", 0, 1000, 30, 1, 0, "px", "ぼかしの長さ"),
        numberParam("angle", "角度", -180, 180, 0, 1, 0, "°", "0° で横（右向き）、90° で下向き"),
        intParam("samples", "サンプル数", 2, 64, 16, "多いほどなめらかで遅くなります"),
        directionParam(),
        mixParam(),
    };
    d.video = makeProcessor(&motionEffect, &motionIdentity);
    return d;
}

EffectDefinition defineDirectionalBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kDirectionalBlur;
    d.info.name = "方向ブラー（シャー）";
    d.info.description = "X・Y の量で指定した方向にぼかします。縦横の量を別々にキーフレームで動かせます";
    d.info.category = model::EffectCategory::Blur;
    d.info.params = {
        pointParam("vector", "X方向・Y方向", -1000, 1000, 20, 0, "ぼかす方向と長さ（オブジェクトの拡大率 1 のときの画素）"),
        numberParam("strength", "強度", 0, 200, 100, 1, 0, "%", "X・Y の量に掛ける倍率"),
        directionParam(),
        intParam("samples", "サンプル数", 2, 64, 16, "多いほどなめらかで遅くなります"),
    };
    d.video = makeProcessor(&directionalEffect, &directionalIdentity);
    return d;
}

} // namespace destiny::render::builtin
