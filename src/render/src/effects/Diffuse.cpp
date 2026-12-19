#include "BlurKernels.h"
#include "BuiltinEffects.h"

#include <algorithm>

namespace destiny::render::builtin {

namespace {

void diffuseEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 20) * (ctx.scaleX + ctx.scaleY) / 2.0;
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    PremulImage soft = PremulImage::from(img.image);
    const int samples = static_cast<int>(e.value("samples", 32));
    lensBlur(soft, r, ctx.draft ? std::max(8, samples / 2) : samples, 0.0, true);
    const PremulImage base = PremulImage::from(img.image);
    const auto k = static_cast<float>(e.value("strength", 50) / 100.0);
    // Screen blend of the soft copy over the picture (premultiplied: also
    // valid for the alpha), so light parts bloom and nothing gets darker.
    PremulImage out = base;
    for (std::size_t i = 0; i < out.v.size(); ++i) {
        const float o = base.v[i] / 255.0f;
        const float s = std::min(1.0f, soft.v[i] / 255.0f * k);
        out.v[i] = (o + s - o * s) * 255.0f;
    }
    img.image = out.toRgba();
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool diffuseIdentity(const model::Effect& e)
{
    return e.value("strength", 50) <= 0.0 || e.value("radius", 20) <= 0.0 || fullyMixed(e);
}

} // namespace

EffectDefinition defineDiffuse()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kDiffuse;
    d.info.name = "拡散";
    d.info.description = "ぼかした光を重ねて、ふんわりと柔らかく輝くようにします（拡散光・ソフトフォーカス）";
    d.info.category = model::EffectCategory::Light;
    d.info.params = {
        numberParam("strength", "強度", 0, 200, 50, 1, 0, "%", "重ねる光の強さ"),
        numberParam("radius", "半径", 0, 300, 20, 1, 1, "px", "光が広がる距離"),
        intParam("samples", "サンプル数", 8, 256, 32, "ぼかしに使う点の数。多いほどなめらかで遅くなります"),
        mixParam(),
    };
    d.video = makeProcessor(&diffuseEffect, &diffuseIdentity);
    return d;
}

} // namespace destiny::render::builtin
