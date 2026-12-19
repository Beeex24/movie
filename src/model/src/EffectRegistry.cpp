#include "destiny/model/EffectRegistry.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>

namespace destiny::model {

namespace {

std::string lowerAscii(std::string_view s)
{
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool contains(std::string_view haystack, const std::string& needleLower)
{
    return lowerAscii(haystack).find(needleLower) != std::string::npos;
}

} // namespace

std::string validateEffectInfo(const EffectInfo& info)
{
    if (info.type.empty() || info.type.find('.') == std::string::npos) {
        return "エフェクトのIDは「提供元.名前」の形式にしてください：" + info.type;
    }
    if (info.name.empty()) {
        return info.type + "：名前がありません";
    }
    if (info.version < 1) {
        return info.type + "：版は 1 以上にしてください";
    }
    std::set<std::string> keys;
    for (const auto& p : info.params) {
        const std::string where = info.type + " / " + p.key + "：";
        if (p.key.empty() || p.key.find('.') != std::string::npos) {
            return where + "パラメータのキーは空にできず、「.」を含められません";
        }
        if (!keys.insert(p.key).second) {
            return where + "パラメータのキーが重複しています";
        }
        if (p.label.empty()) {
            return where + "表示名がありません";
        }
        if (p.previewHandle && p.type != EffectParamType::Point) {
            return where + "プレビュー上の操作は座標のパラメータにだけ使えます";
        }
        switch (p.type) {
        case EffectParamType::Number:
        case EffectParamType::Integer:
        case EffectParamType::Point:
            if (!(p.min <= p.max) || !(p.step > 0)) {
                return where + "範囲か刻みが不正です";
            }
            if (!checkParamValue(p, p.defaultValue).empty() ||
                (p.type == EffectParamType::Point && !checkParamValue(p, p.defaultY).empty())) {
                return where + "初期値が範囲外です";
            }
            break;
        case EffectParamType::Choice:
            if (p.choices.empty() || !checkParamValue(p, p.defaultValue).empty()) {
                return where + "選択肢がないか、初期値が選択肢の外です";
            }
            break;
        case EffectParamType::Bool:
        case EffectParamType::Color:
            if (!checkParamValue(p, p.defaultValue).empty()) {
                return where + "初期値が不正です";
            }
            break;
        case EffectParamType::Text: break;
        }
    }
    return {};
}

std::string EffectRegistry::add(EffectInfo info)
{
    if (std::string err = validateEffectInfo(info); !err.empty()) {
        return err;
    }
    const std::unique_lock lock(m_mutex);
    for (const auto& item : m_items) {
        if (item->type == info.type) {
            return "エフェクトのIDが重複しています：" + info.type;
        }
    }
    m_items.push_back(std::make_unique<const EffectInfo>(std::move(info)));
    return {};
}

const EffectInfo* EffectRegistry::find(std::string_view type) const
{
    const std::shared_lock lock(m_mutex);
    for (const auto& item : m_items) {
        if (item->type == type) {
            return item.get();
        }
    }
    return nullptr;
}

std::vector<const EffectInfo*> EffectRegistry::all() const
{
    const std::shared_lock lock(m_mutex);
    std::vector<const EffectInfo*> out;
    out.reserve(m_items.size());
    for (const auto& item : m_items) {
        out.push_back(item.get());
    }
    return out;
}

std::vector<const EffectInfo*> EffectRegistry::search(std::string_view query, std::optional<EffectTarget> target) const
{
    const std::string q = lowerAscii(query);
    std::vector<const EffectInfo*> byName;  // matches in the name come first
    std::vector<const EffectInfo*> byOther; // then id, category, description
    for (const EffectInfo* info : all()) {
        if (target && info->target != *target) {
            continue;
        }
        if (q.empty() || contains(info->name, q)) {
            byName.push_back(info);
        } else if (contains(info->type, q) || contains(categoryName(info->category), q) ||
                   contains(info->description, q)) {
            byOther.push_back(info);
        }
    }
    byName.insert(byName.end(), byOther.begin(), byOther.end());
    return byName;
}

std::size_t EffectRegistry::size() const
{
    const std::shared_lock lock(m_mutex);
    return m_items.size();
}

EffectRegistry& effectRegistry()
{
    static EffectRegistry registry;
    return registry;
}

} // namespace destiny::model
