#include "BuiltinEffects.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

void factors(const model::Effect& e, double& sx, double& sy)
{
    const double base = e.value("scale", 100) / 100.0;
    sx = base * e.value("scaleX", 100) / 100.0;
    sy = base * e.value("scaleY", 100) / 100.0;
}

void scaleEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    double sx = 1;
    double sy = 1;
    factors(e, sx, sy);
    if (std::abs(sx - 1.0) < 1e-12 && std::abs(sy - 1.0) < 1e-12) {
        return;
    }
    // The image centre (offset from the object's position) moves away from / towards the pivot.
    double px = 0;
    double py = 0;
    pivotOf(e, ctx, px, py);
    img.offsetX = px + (img.offsetX - px) * sx;
    img.offsetY = py + (img.offsetY - py) * sy;
    const double fw = img.image.width * sx;
    const double fh = img.image.height * sy;
    if (fw < 0.5 || fh < 0.5) {
        img.image = RgbaImage();
        return;
    }
    const int w = static_cast<int>(std::lround(fw));
    const int h = static_cast<int>(std::lround(fh));
    if (w > kMaxSide || h > kMaxSide) {
        return; // refuse absurd sizes rather than exhausting memory
    }
    const bool nearest = static_cast<int>(e.value("interpolation", 0)) == 1;
    img.image = resampleAffine(img.image, w, h, static_cast<double>(img.image.width) / w, 0, 0, 0,
                               static_cast<double>(img.image.height) / h, 0, nearest);
}

bool scaleIdentity(const model::Effect& e)
{
    double sx = 1;
    double sy = 1;
    factors(e, sx, sy);
    return std::abs(sx - 1.0) < 1e-12 && std::abs(sy - 1.0) < 1e-12;
}

} // namespace

EffectDefinition defineScale()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kScale;
    d.info.name = "拡大縮小";
    d.info.description = "指定した中心（既定はオブジェクトの基準点）で拡大・縮小します（標準の拡大率とは別に重ねられます）";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        numberParam("scale", "拡大率", 1, 1000, 100, 1, 1, "%"),
        numberParam("scaleX", "X倍率", 1, 1000, 100, 1, 1, "%", "拡大率に掛ける横方向の倍率"),
        numberParam("scaleY", "Y倍率", 1, 1000, 100, 1, 1, "%", "拡大率に掛ける縦方向の倍率"),
        pivotParam("拡大・縮小の中心（オブジェクトの基準点からの位置）。プレビューの十字の印をドラッグしても変えられます"),
        choiceParam("interpolation", "補間方式", {"なめらか（双線形）", "ドット（最近傍）"}, 0,
                    "なめらか：画素の間を補います。ドット：画素をそのまま大きくします（ドット絵向き）"),
    };
    d.video = makeProcessor(&scaleEffect, &scaleIdentity);
    return d;
}

} // namespace destiny::render::builtin
