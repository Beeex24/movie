#include "BuiltinEffects.h"

#include "destiny/model/EffectRegistry.h"
#include "destiny/render/ShapeGeometry.h"

#include <algorithm>
#include <mutex>
#include <stdexcept>

namespace destiny::render {

namespace builtin {

model::EffectParamInfo numberParam(std::string key, std::string label, double min, double max, double def,
                                   double step, int decimals, std::string unit, std::string description,
                                   model::ParamUi ui)
{
    model::EffectParamInfo p;
    p.key = std::move(key);
    p.label = std::move(label);
    p.type = model::EffectParamType::Number;
    p.min = min;
    p.max = max;
    p.defaultValue = def;
    p.step = step;
    p.decimals = decimals;
    p.unit = std::move(unit);
    p.description = std::move(description);
    p.ui = ui;
    return p;
}

model::EffectParamInfo boolParam(std::string key, std::string label, bool def, std::string description)
{
    model::EffectParamInfo p;
    p.key = std::move(key);
    p.label = std::move(label);
    p.type = model::EffectParamType::Bool;
    p.defaultValue = def ? 1.0 : 0.0;
    p.description = std::move(description);
    p.animatable = false;
    return p;
}

model::EffectParamInfo intParam(std::string key, std::string label, int min, int max, int def,
                                std::string description)
{
    model::EffectParamInfo p = numberParam(std::move(key), std::move(label), min, max, def, 1, 0, {},
                                           std::move(description), model::ParamUi::SpinBox);
    p.type = model::EffectParamType::Integer;
    return p;
}

model::EffectParamInfo pivotParam(std::string description)
{
    model::EffectParamInfo p = pointParam("center", "中心", -8000, 8000, 0, 0, std::move(description));
    p.previewHandle = true;
    p.handleOrigin = model::EffectParamInfo::HandleOrigin::ObjectAnchor;
    return p;
}

void pivotOf(const model::Effect& e, const EffectContext& ctx, double& px, double& py)
{
    px = e.value("center.x") * ctx.scaleX;
    py = e.value("center.y") * ctx.scaleY;
}

RgbaImage padImage(const RgbaImage& img, int padX, int padY)
{
    if (padX <= 0 && padY <= 0) {
        return img;
    }
    RgbaImage out(img.width + 2 * padX, img.height + 2 * padY, 0, 0, 0, 0);
    for (int y = 0; y < img.height; ++y) {
        std::copy(img.pixel(0, y), img.pixel(0, y) + sz(img.width) * 4, out.pixel(padX, y + padY));
    }
    return out;
}

model::EffectParamInfo colorParam(std::string key, std::string label, std::uint32_t rgba, std::string description)
{
    model::EffectParamInfo p;
    p.key = std::move(key);
    p.label = std::move(label);
    p.type = model::EffectParamType::Color;
    p.defaultValue = static_cast<double>(rgba);
    p.description = std::move(description);
    p.animatable = false;
    return p;
}

model::EffectParamInfo choiceParam(std::string key, std::string label, std::vector<std::string> choices, int def,
                                   std::string description)
{
    model::EffectParamInfo p;
    p.key = std::move(key);
    p.label = std::move(label);
    p.type = model::EffectParamType::Choice;
    p.choices = std::move(choices);
    p.max = static_cast<double>(p.choices.size()) - 1.0;
    p.defaultValue = def;
    p.description = std::move(description);
    p.animatable = false;
    return p;
}

model::EffectParamInfo pointParam(std::string key, std::string label, double min, double max, double defX,
                                  double defY, std::string description)
{
    model::EffectParamInfo p;
    p.key = std::move(key);
    p.label = std::move(label);
    p.type = model::EffectParamType::Point;
    p.min = min;
    p.max = max;
    p.defaultValue = defX;
    p.defaultY = defY;
    p.step = 1;
    p.decimals = 1;
    p.unit = "px";
    p.description = std::move(description);
    p.ui = model::ParamUi::SpinBox;
    return p;
}

model::EffectParamInfo mixParam()
{
    return numberParam("mix", "元画像との混合", 0, 100, 0, 1, 0, "%", "0% で効果のみ、100% で元の画像のままになります");
}

void applyMix(EffectedImage& img, const RgbaImage& original, const model::Effect& e)
{
    mixWithOriginal(img.image, original, e.value("mix", 0) / 100.0);
}

bool fullyMixed(const model::Effect& e)
{
    return e.value("mix", 0) >= 100.0;
}

} // namespace builtin

void registerBuiltinEffects()
{
    static std::once_flag once;
    std::call_once(once, [] {
        // Menu order within each category follows this list.
        const EffectDefinition all[] = {
            builtin::defineColorCorrection(),
            builtin::defineColorTone(),
            builtin::defineMonochrome(),
            builtin::defineInvert(),
            builtin::defineColorShift(),
            builtin::defineColorRange(),
            builtin::defineToneCurve(),
            builtin::defineLevels(),
            builtin::defineLut(),
            builtin::defineChromaKey(),
            builtin::defineLumaKey(),
            builtin::defineGaussianBlur(),
            builtin::defineRadialBlur(),
            builtin::defineMotionBlur(),
            builtin::defineLensBlur(),
            builtin::defineDirectionalBlur(),
            builtin::definePartialBlur(),
            builtin::defineSharpen(),
            builtin::defineEdge(),
            builtin::defineRaster(),
            builtin::defineMosaic(),
            builtin::defineCrop(),
            builtin::defineScale(),
            builtin::defineRotate(),
            builtin::defineFlip(),
            builtin::defineMask(),
            builtin::defineDisplacementMap(),
            builtin::defineCornerPin(),
            builtin::defineMeshWarp(),
            builtin::defineBezierWarp(),
            builtin::defineTurbulentDisplace(),
            builtin::defineVibrate(),
            builtin::defineGlow(),
            builtin::defineEmission(),
            builtin::defineBloom(),
            builtin::defineLensFlare(),
            builtin::defineDiffuse(),
            builtin::defineFlash(),
            builtin::defineFade(),
            builtin::defineWipe(),
            builtin::defineImageLoop(),
            builtin::defineRgbShift(),
            builtin::defineChannelSplit(),
            builtin::defineChromaticAberration(),
            builtin::defineFractalNoise(),
            builtin::defineVolume(),
        };
        std::vector<EffectDefinition> list(std::begin(all), std::end(all));
        for (auto& t : builtin::defineTransitions()) {
            list.push_back(std::move(t));
        }
        for (const auto& d : list) {
            if (std::string err = registerEffect(d); !err.empty()) {
                // A broken built-in definition is a programming error: fail loudly in tests.
                throw std::logic_error("built-in effect: " + err);
            }
        }
        // シェイプ: a generator whose outline the engine needs (パスに沿って移動);
        // the app adds the drawing.
        if (!model::findEffectInfo(model::effect_type::kShape)) {
            if (std::string err = model::effectRegistry().add(shapeObjectInfo()); !err.empty()) {
                throw std::logic_error("shape: " + err);
            }
        }
    });
}

} // namespace destiny::render
