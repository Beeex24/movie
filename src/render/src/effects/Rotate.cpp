#include "BuiltinEffects.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

void rotateEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    // Rotation is clockwise on screen. Object pixels are not square when the
    // object is stretched, so rotate in object space: undo the stretch, rotate, redo.
    double deg = std::fmod(e.value("angle", 0), 360.0);
    if (std::abs(deg) < 1e-9) {
        return;
    }
    const double rad = deg * kPi / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double kx = ctx.scaleX > 0 ? ctx.scaleX : 1.0;
    const double ky = ctx.scaleY > 0 ? ctx.scaleY : 1.0;
    // Forward map in image pixels: M = S * R * S^-1 with S = diag(kx, ky).
    const double m00 = cs;
    const double m01 = -sn * kx / ky;
    const double m10 = sn * ky / kx;
    const double m11 = cs;
    // The image centre turns around the pivot (offsets are from the object's position).
    double px = 0;
    double py = 0;
    pivotOf(e, ctx, px, py);
    const double ox = img.offsetX - px;
    const double oy = img.offsetY - py;
    img.offsetX = px + m00 * ox + m01 * oy;
    img.offsetY = py + m10 * ox + m11 * oy;

    const double W = img.image.width;
    const double H = img.image.height;
    const double bw = std::abs(m00) * W + std::abs(m01) * H;
    const double bh = std::abs(m10) * W + std::abs(m11) * H;
    const int ow = std::max(1, static_cast<int>(std::ceil(bw - 1e-6)));
    const int oh = std::max(1, static_cast<int>(std::ceil(bh - 1e-6)));
    if (ow > kMaxSide || oh > kMaxSide) {
        return;
    }
    // Inverse of M (det = cs^2 + sn^2 = 1).
    const double i00 = m11;
    const double i01 = -m01;
    const double i10 = -m10;
    const double i11 = m00;
    const double cx = ow / 2.0;
    const double cy = oh / 2.0;
    img.image = resampleAffine(img.image, ow, oh, i00, i01, -i00 * cx - i01 * cy + W / 2.0, i10, i11,
                               -i10 * cx - i11 * cy + H / 2.0);
}

bool rotateIdentity(const model::Effect& e)
{
    return std::abs(std::fmod(e.value("angle", 0), 360.0)) < 1e-9;
}

} // namespace

EffectDefinition defineRotate()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kRotate;
    d.info.name = "回転";
    d.info.description = "指定した中心（既定はオブジェクトの基準点）で回転します。縦横の比率を変えたオブジェクトでは、変形前の形で回します";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        numberParam("angle", "角度", -3600, 3600, 0, 1, 1, "°", "時計回りが＋", model::ParamUi::SpinBox),
        pivotParam("回転の中心（オブジェクトの基準点からの位置）。プレビューの十字の印をドラッグしても変えられます"),
    };
    d.video = makeProcessor(&rotateEffect, &rotateIdentity);
    return d;
}

} // namespace destiny::render::builtin
