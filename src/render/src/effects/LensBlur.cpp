#include "BlurKernels.h"
#include "BuiltinEffects.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

constexpr int kSamples[3] = {24, 48, 96};

void lensEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 8) * (ctx.scaleX + ctx.scaleY) / 2.0;
    const bool fixed = e.value("fixedSize", 0) >= 0.5;
    const int pad = fixed ? 0 : static_cast<int>(std::ceil(r - 1e-9));
    if (img.image.width + 2 * pad > kMaxSide || img.image.height + 2 * pad > kMaxSide) {
        return;
    }
    const int q = std::clamp(static_cast<int>(e.value("quality", 1)), 0, 2);
    PremulImage p = PremulImage::from(img.image, pad, pad);
    lensBlur(p, r, ctx.draft ? kSamples[0] : kSamples[q], e.value("strength", 30) / 100.0, fixed);
    img.image = p.toRgba();
}

bool lensIdentity(const model::Effect& e)
{
    return e.value("radius", 8) < 0.5 && e.value("fixedSize", 0) >= 0.5;
}

} // namespace

EffectDefinition defineLensBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kLensBlur;
    d.info.name = "レンズブラー";
    d.info.description = "カメラのピンぼけのように、円形にぼかします。明るい部分は丸い光（玉ボケ）になります";
    d.info.category = model::EffectCategory::Blur;
    d.info.params = {
        numberParam("strength", "強度", 0, 100, 30, 1, 0, "%", "明るい部分を強調して、玉ボケを目立たせる度合い"),
        numberParam("radius", "半径", 0, 200, 8, 0.5, 1, "px", "ぼけの円の半径（オブジェクトの拡大率 1 のときの画素）"),
        choiceParam("quality", "品質", {"速い", "標準", "高い"}, 1, "円の中で読む点の数（24・48・96）"),
        boolParam("fixedSize", "サイズを固定", false,
                  "エッジ処理。オフ：ぼけた分だけ画像が広がります。オン：大きさを変えず、端の色を延長します"),
    };
    d.video = makeProcessor(&lensEffect, &lensIdentity);
    return d;
}

} // namespace destiny::render::builtin
