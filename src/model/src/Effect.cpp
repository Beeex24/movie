#include "destiny/model/Effect.h"

#include "destiny/model/Project.h"

#include <algorithm>
#include <cmath>

namespace destiny::model {

namespace {

EffectParamInfo number(std::string key, std::string label, double min, double max, double def, double step,
                       int decimals, std::string unit)
{
    return {std::move(key), std::move(label), EffectParamType::Number, min, max, def, step, decimals, std::move(unit)};
}

EffectParamInfo boolean(std::string key, std::string label, bool def)
{
    return {std::move(key), std::move(label), EffectParamType::Bool, 0.0, 1.0, def ? 1.0 : 0.0, 1.0, 0, {}};
}

std::vector<EffectInfo> buildCatalog()
{
    using namespace effect_type;
    std::vector<EffectInfo> c;
    c.push_back({kColor, 1, "色調補正", "色", EffectTarget::Visual,
                 {number("brightness", "明るさ", -100, 100, 0, 1, 0, ""),
                  number("contrast", "コントラスト", -100, 100, 0, 1, 0, ""),
                  number("saturation", "彩度", 0, 200, 100, 1, 0, "%"),
                  number("gamma", "ガンマ", 0.1, 4.0, 1.0, 0.05, 2, ""),
                  number("hue", "色相", -180, 180, 0, 1, 0, "°")}});
    c.push_back({kBlur, 1, "ぼかし", "ぼかし・シャープ", EffectTarget::Visual,
                 {number("radius", "範囲", 0, 500, 10, 1, 1, "px"), boolean("fixedSize", "サイズを固定", false)}});
    c.push_back({kSharpen, 1, "シャープ", "ぼかし・シャープ", EffectTarget::Visual,
                 {number("amount", "強さ", 0, 500, 100, 5, 0, "%"), number("radius", "範囲", 0.5, 50, 2, 0.5, 1, "px")}});
    c.push_back({kCrop, 1, "クロップ", "変形", EffectTarget::Visual,
                 {number("top", "上", 0, 8000, 0, 1, 0, "px"), number("bottom", "下", 0, 8000, 0, 1, 0, "px"),
                  number("left", "左", 0, 8000, 0, 1, 0, "px"), number("right", "右", 0, 8000, 0, 1, 0, "px")}});
    c.push_back({kScale, 1, "拡大縮小", "変形", EffectTarget::Visual,
                 {number("scale", "拡大率", 1, 1000, 100, 1, 1, "%"), number("scaleX", "横", 1, 1000, 100, 1, 1, "%"),
                  number("scaleY", "縦", 1, 1000, 100, 1, 1, "%")}});
    c.push_back({kRotate, 1, "回転", "変形", EffectTarget::Visual, {number("angle", "角度", -3600, 3600, 0, 1, 1, "°")}});
    c.push_back({kFade, 1, "フェード", "透明度", EffectTarget::Visual,
                 {number("fadeIn", "イン", 0, 60, 0.5, 0.1, 2, "秒"), number("fadeOut", "アウト", 0, 60, 0.5, 0.1, 2, "秒")}});
    c.push_back({kVolume, 1, "音量調整", "音声", EffectTarget::Audio, {number("gain", "音量", 0, 400, 100, 1, 0, "%")}});
    return c;
}

} // namespace

const EffectParamInfo* EffectInfo::param(std::string_view key) const
{
    for (const auto& p : params) {
        if (p.key == key) {
            return &p;
        }
    }
    return nullptr;
}

bool EffectInfo::appliesTo(ClipKind kind) const
{
    return target == EffectTarget::Audio ? kind == ClipKind::Audio : kind != ClipKind::Audio;
}

double Effect::value(const std::string& key, double fallback) const
{
    const auto it = params.find(key);
    return it == params.end() ? fallback : it->second;
}

const std::vector<EffectInfo>& effectCatalog()
{
    static const std::vector<EffectInfo> catalog = buildCatalog();
    return catalog;
}

const EffectInfo* findEffectInfo(std::string_view type)
{
    for (const auto& info : effectCatalog()) {
        if (info.type == type) {
            return &info;
        }
    }
    return nullptr;
}

Effect makeEffect(const EffectInfo& info)
{
    Effect e;
    e.id = Uuid::generate();
    e.type = info.type;
    e.version = info.version;
    for (const auto& p : info.params) {
        e.params[p.key] = p.defaultValue;
    }
    return e;
}

void normalizeEffect(Effect& effect)
{
    const EffectInfo* info = findEffectInfo(effect.type);
    if (!info) {
        return;
    }
    for (const auto& p : info->params) {
        auto [it, inserted] = effect.params.try_emplace(p.key, p.defaultValue);
        double& v = it->second;
        if (!std::isfinite(v)) {
            v = p.defaultValue;
        }
        v = std::clamp(v, p.min, p.max);
        if (p.type == EffectParamType::Bool) {
            v = v >= 0.5 ? 1.0 : 0.0;
        }
    }
}

} // namespace destiny::model
