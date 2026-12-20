#include "destiny/model/Effect.h"

#include "destiny/model/EffectRegistry.h"
#include "destiny/model/Project.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace destiny::model {

const char* categoryName(EffectCategory c) noexcept
{
    switch (c) {
    case EffectCategory::Blur: return "ブラー・ぼかし";
    case EffectCategory::Color: return "色調・色彩";
    case EffectCategory::Transform: return "画面変形";
    case EffectCategory::Light: return "光・発光";
    case EffectCategory::Staging: return "演出";
    case EffectCategory::Texture: return "ノイズ・質感";
    case EffectCategory::Special: return "特殊エフェクト";
    case EffectCategory::Audio: return "音声";
    case EffectCategory::Other: return "その他";
    }
    return "その他";
}

const std::vector<EffectCategory>& allCategories()
{
    static const std::vector<EffectCategory> all = {
        EffectCategory::Blur,    EffectCategory::Color,   EffectCategory::Transform,
        EffectCategory::Light,   EffectCategory::Staging, EffectCategory::Texture,
        EffectCategory::Special, EffectCategory::Audio,   EffectCategory::Other,
    };
    return all;
}

std::vector<std::string> EffectParamInfo::numericKeys() const
{
    switch (type) {
    case EffectParamType::Text: return {};
    case EffectParamType::Point: return {key + ".x", key + ".y"};
    default: return {key};
    }
}

bool EffectParamInfo::keyframeable() const noexcept
{
    const bool numeric = type == EffectParamType::Number || type == EffectParamType::Integer ||
                         type == EffectParamType::Point;
    return animatable && numeric;
}

const EffectParamInfo* EffectInfo::param(std::string_view key) const
{
    for (const auto& p : params) {
        if (p.key == key) {
            return &p;
        }
    }
    return nullptr;
}

const EffectParamInfo* EffectInfo::paramForNumericKey(std::string_view key) const
{
    for (const auto& p : params) {
        for (const auto& k : p.numericKeys()) {
            if (k == key) {
                return &p;
            }
        }
    }
    return nullptr;
}

bool EffectInfo::appliesTo(ClipKind kind) const
{
    switch (target) {
    case EffectTarget::Audio: return kind == ClipKind::Audio;
    case EffectTarget::Visual: return isVisual(kind);
    case EffectTarget::Transition: return false; // not an effect-chain effect (see Clip::transitionIn)
    case EffectTarget::Generator: return false;  // not an effect-chain effect (see Clip::generator)
    }
    return false;
}

double Effect::value(const std::string& key, double fallback) const
{
    const auto it = params.find(key);
    return it == params.end() ? fallback : it->second;
}

std::string Effect::textValue(const std::string& key, const std::string& fallback) const
{
    const auto it = text.find(key);
    return it == text.end() ? fallback : it->second;
}

std::vector<const EffectInfo*> effectCatalog()
{
    return effectRegistry().all();
}

const EffectInfo* findEffectInfo(std::string_view type)
{
    return effectRegistry().find(type);
}

Effect makeEffect(const EffectInfo& info)
{
    Effect e;
    e.id = Uuid::generate();
    e.type = info.type;
    e.version = info.version;
    for (const auto& p : info.params) {
        switch (p.type) {
        case EffectParamType::Text: e.text[p.key] = p.defaultText; break;
        case EffectParamType::Point:
            e.params[p.key + ".x"] = p.defaultValue;
            e.params[p.key + ".y"] = p.defaultY;
            break;
        default: e.params[p.key] = p.defaultValue; break;
        }
    }
    return e;
}

std::string checkParamValue(const EffectParamInfo& p, double v)
{
    const std::string bad = p.label + " が範囲外です";
    if (!std::isfinite(v)) {
        return bad;
    }
    switch (p.type) {
    case EffectParamType::Number:
    case EffectParamType::Point: return v < p.min || v > p.max ? bad : std::string();
    case EffectParamType::Integer: return v < p.min || v > p.max || v != std::floor(v) ? bad : std::string();
    case EffectParamType::Bool: return v == 0.0 || v == 1.0 ? std::string() : bad;
    case EffectParamType::Choice:
        return v >= 0 && v < static_cast<double>(p.choices.size()) && v == std::floor(v) ? std::string() : bad;
    case EffectParamType::Color: return v >= 0 && v <= 4294967295.0 && v == std::floor(v) ? std::string() : bad;
    case EffectParamType::Text: return bad; // not a number
    }
    return bad;
}

namespace {

double repaired(const EffectParamInfo& p, double v, double fallback)
{
    if (!std::isfinite(v)) {
        return fallback;
    }
    switch (p.type) {
    case EffectParamType::Number:
    case EffectParamType::Point: return std::clamp(v, p.min, p.max);
    case EffectParamType::Integer: return std::clamp(std::round(v), p.min, p.max);
    case EffectParamType::Bool: return v >= 0.5 ? 1.0 : 0.0;
    case EffectParamType::Choice:
        return std::clamp(std::round(v), 0.0, std::max(0.0, static_cast<double>(p.choices.size()) - 1.0));
    case EffectParamType::Color: return std::clamp(std::round(v), 0.0, 4294967295.0);
    case EffectParamType::Text: return v;
    }
    return v;
}

} // namespace

void normalizeEffect(Effect& effect)
{
    const EffectInfo* info = findEffectInfo(effect.type);
    if (!info) {
        return;
    }
    for (const auto& p : info->params) {
        if (p.type == EffectParamType::Text) {
            effect.text.try_emplace(p.key, p.defaultText);
            continue;
        }
        const auto keys = p.numericKeys();
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const double def = (p.type == EffectParamType::Point && i == 1) ? p.defaultY : p.defaultValue;
            auto [it, inserted] = effect.params.try_emplace(keys[i], def);
            it->second = repaired(p, it->second, def);
        }
    }
}

std::string colorToString(std::uint32_t rgba)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%08X", rgba);
    return buf;
}

std::optional<std::uint32_t> colorFromString(std::string_view text)
{
    if (text.size() != 9 || text[0] != '#') {
        return std::nullopt;
    }
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < 9; ++i) {
        const char c = text[i];
        int d = 0;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            d = c - 'A' + 10;
        } else {
            return std::nullopt;
        }
        v = (v << 4) | static_cast<std::uint32_t>(d);
    }
    return v;
}

} // namespace destiny::model
