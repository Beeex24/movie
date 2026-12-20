#include "destiny/model/EffectChain.h"

#include "destiny/model/EffectPreset.h"
#include "destiny/model/EffectRegistry.h"

#include <algorithm>
#include <cmath>

namespace destiny::model::chain {

namespace {

EditResult notFound()
{
    return EditResult::failure("エフェクトが見つかりません");
}

Effect* findIn(std::vector<Effect>& c, const EffectId& id)
{
    const auto it = std::find_if(c.begin(), c.end(), [&](const Effect& e) { return e.id == id; });
    return it == c.end() ? nullptr : &*it;
}

const EffectInfo* knownInfo(const Effect& e)
{
    return findEffectInfo(e.type);
}

} // namespace

int indexOf(const std::vector<Effect>& c, const EffectId& id)
{
    for (std::size_t i = 0; i < c.size(); ++i) {
        if (c[i].id == id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

EditResult add(std::vector<Effect>& c, ClipKind kind, Effect effect, std::size_t index)
{
    const EffectInfo* info = findEffectInfo(effect.type);
    if (!info) {
        return EditResult::failure("不明なエフェクトです");
    }
    if (!info->appliesTo(kind)) {
        if (info->target == EffectTarget::Transition) {
            return EditResult::failure("シーンチェンジはエフェクトとしては追加できません（オブジェクトの始まりに設定します）");
        }
        if (info->target == EffectTarget::Generator) {
            return EditResult::failure("カスタムオブジェクトはエフェクトとしては追加できません");
        }
        return EditResult::failure(info->target == EffectTarget::Audio ? "音声クリップにだけ追加できるエフェクトです"
                                                                        : "映像・画像・テキストにだけ追加できるエフェクトです");
    }
    if (effect.id.isNull()) {
        return EditResult::failure("エフェクトIDが空です");
    }
    if (indexOf(c, effect.id) >= 0) {
        return EditResult::failure("エフェクトIDが重複しています");
    }
    for (const auto& p : info->params) {
        if (p.type == EffectParamType::Text) {
            effect.text.try_emplace(p.key, p.defaultText);
            continue;
        }
        const auto keys = p.numericKeys();
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto it = effect.params.find(keys[i]);
            if (it == effect.params.end()) {
                effect.params[keys[i]] = (p.type == EffectParamType::Point && i == 1) ? p.defaultY : p.defaultValue;
            } else if (std::string err = checkParamValue(p, it->second); !err.empty()) {
                return EditResult::failure(err);
            }
        }
    }
    effect.version = info->version;
    index = std::min(index, c.size());
    c.insert(c.begin() + static_cast<std::ptrdiff_t>(index), std::move(effect));
    return EditResult::success();
}

EditResult remove(std::vector<Effect>& c, const EffectId& id)
{
    const int i = indexOf(c, id);
    if (i < 0) {
        return notFound();
    }
    c.erase(c.begin() + i);
    return EditResult::success();
}

EditResult duplicate(std::vector<Effect>& c, const EffectId& id, const EffectId& newId)
{
    const int i = indexOf(c, id);
    if (i < 0) {
        return notFound();
    }
    if (newId.isNull() || indexOf(c, newId) >= 0) {
        return EditResult::failure("エフェクトIDが空か重複しています");
    }
    Effect copy = c[static_cast<std::size_t>(i)];
    copy.id = newId;
    c.insert(c.begin() + i + 1, std::move(copy));
    return EditResult::success();
}

EditResult move(std::vector<Effect>& c, const EffectId& id, std::size_t newIndex)
{
    const int i = indexOf(c, id);
    if (i < 0) {
        return notFound();
    }
    newIndex = std::min(newIndex, c.size() - 1);
    if (newIndex == static_cast<std::size_t>(i)) {
        return EditResult::success();
    }
    Effect moving = std::move(c[static_cast<std::size_t>(i)]);
    c.erase(c.begin() + i);
    c.insert(c.begin() + static_cast<std::ptrdiff_t>(newIndex), std::move(moving));
    return EditResult::success();
}

EditResult setEnabled(std::vector<Effect>& c, const EffectId& id, bool enabled)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    e->enabled = enabled;
    return EditResult::success();
}

EditResult setParam(std::vector<Effect>& c, const EffectId& id, const std::string& key, double value)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    const EffectInfo* info = knownInfo(*e);
    if (!info) {
        return EditResult::failure("不明なエフェクトのため変更できません");
    }
    const EffectParamInfo* p = info->paramForNumericKey(key);
    if (!p) {
        return EditResult::failure("不明なパラメータです");
    }
    if (std::string err = checkParamValue(*p, value); !err.empty()) {
        return EditResult::failure(err);
    }
    e->params[key] = value;
    return EditResult::success();
}

EditResult setText(std::vector<Effect>& c, const EffectId& id, const std::string& key, std::string value)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    const EffectInfo* info = knownInfo(*e);
    const EffectParamInfo* p = info ? info->param(key) : nullptr;
    if (!p || p->type != EffectParamType::Text) {
        return EditResult::failure("不明なパラメータです");
    }
    e->text[key] = std::move(value);
    return EditResult::success();
}

EditResult reset(std::vector<Effect>& c, const EffectId& id)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    const EffectInfo* info = knownInfo(*e);
    if (!info) {
        return EditResult::failure("不明なエフェクトのため初期化できません");
    }
    const Effect fresh = makeEffect(*info);
    e->params = fresh.params;
    e->text = fresh.text;
    e->animations.clear();
    e->version = info->version;
    return EditResult::success();
}

EditResult rename(std::vector<Effect>& c, const EffectId& id, std::string name)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    // Trim surrounding spaces; an empty name means "use the effect's name".
    const auto first = name.find_first_not_of(" \t\r\n");
    const auto last = name.find_last_not_of(" \t\r\n");
    e->name = first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
    return EditResult::success();
}

EditResult applyPreset(std::vector<Effect>& c, const EffectId& id, const EffectPreset& preset)
{
    Effect* e = findIn(c, id);
    if (!e) {
        return notFound();
    }
    if (preset.effectType != e->type) {
        return EditResult::failure("別の種類のエフェクトのプリセットです");
    }
    const EffectInfo* info = knownInfo(*e);
    if (!info) {
        return EditResult::failure("不明なエフェクトです");
    }
    Effect next = *e;
    for (const auto& [key, value] : preset.params) {
        const EffectParamInfo* p = info->paramForNumericKey(key);
        if (!p || !std::isfinite(value)) {
            continue; // removed in a newer version of the effect: ignore
        }
        double v = value;
        if (p->type == EffectParamType::Number || p->type == EffectParamType::Point) {
            v = std::clamp(v, p->min, p->max);
        }
        if (!checkParamValue(*p, v).empty()) {
            continue;
        }
        next.params[key] = v;
        next.animations.erase(key);
    }
    for (const auto& [key, value] : preset.text) {
        const EffectParamInfo* p = info->param(key);
        if (p && p->type == EffectParamType::Text) {
            next.text[key] = value;
        }
    }
    *e = std::move(next);
    return EditResult::success();
}

} // namespace destiny::model::chain
