#include "BuiltinEffects.h"

#include <cmath>
#include <cstring>

namespace destiny::render::builtin {

namespace {

void cropEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    RgbaImage& src = img.image;
    const int top = static_cast<int>(std::lround(e.value("top", 0) * ctx.scaleY));
    const int bottom = static_cast<int>(std::lround(e.value("bottom", 0) * ctx.scaleY));
    const int left = static_cast<int>(std::lround(e.value("left", 0) * ctx.scaleX));
    const int right = static_cast<int>(std::lround(e.value("right", 0) * ctx.scaleX));
    if (top == 0 && bottom == 0 && left == 0 && right == 0) {
        return;
    }
    const int w = src.width - left - right;
    const int h = src.height - top - bottom;
    img.offsetX += (left - right) / 2.0;
    img.offsetY += (top - bottom) / 2.0;
    if (w <= 0 || h <= 0) {
        img.image = RgbaImage();
        return;
    }
    RgbaImage out(w, h, 0, 0, 0, 0);
    for (int y = 0; y < h; ++y) {
        std::memcpy(out.pixel(0, y), src.pixel(left, y + top), sz(w) * 4);
    }
    img.image = std::move(out);
}

} // namespace

EffectDefinition defineCrop()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kCrop;
    d.info.name = "クロップ";
    d.info.description = "上下左右を切り取ります。残った部分は元の位置に留まります";
    d.info.category = model::EffectCategory::Transform;
    const auto side = [](const char* key, const char* label) {
        return numberParam(key, label, 0, 8000, 0, 1, 0, "px", "オブジェクトの拡大率 1 のときの画素", model::ParamUi::SpinBox);
    };
    d.info.params = {side("top", "上"), side("bottom", "下"), side("left", "左"), side("right", "右")};
    d.video = makeProcessor(&cropEffect);
    return d;
}

} // namespace destiny::render::builtin
