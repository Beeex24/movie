// edit::*Effect: find the clip (refusing locked tracks) and apply the chain
// operation from EffectChain.cpp.

#include "EditDetail.h"

#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectPreset.h"

namespace destiny::model::edit {

namespace {

template <typename Op>
EditResult onChain(Timeline& tl, const ClipId& clipId, Op&& op)
{
    Clip* c = nullptr;
    if (auto r = detail::modifiableClip(tl, clipId, &c); !r) {
        return r;
    }
    return op(*c);
}

} // namespace

EditResult addEffect(Timeline& tl, const ClipId& clip, Effect effect, std::size_t index)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::add(c.effects, c.kind, std::move(effect), index); });
}

EditResult removeEffect(Timeline& tl, const ClipId& clip, const EffectId& effect)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::remove(c.effects, effect); });
}

EditResult duplicateEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, EffectId* created)
{
    const EffectId copy = Uuid::generate();
    auto r = onChain(tl, clip, [&](Clip& c) { return chain::duplicate(c.effects, effect, copy); });
    if (r && created) {
        *created = copy;
    }
    return r;
}

EditResult moveEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, std::size_t newIndex)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::move(c.effects, effect, newIndex); });
}

EditResult setEffectEnabled(Timeline& tl, const ClipId& clip, const EffectId& effect, bool enabled)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::setEnabled(c.effects, effect, enabled); });
}

EditResult setEffectParam(Timeline& tl, const ClipId& clip, const EffectId& effect, const std::string& key, double value)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::setParam(c.effects, effect, key, value); });
}

EditResult setEffectText(Timeline& tl, const ClipId& clip, const EffectId& effect, const std::string& key,
                         std::string value)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::setText(c.effects, effect, key, std::move(value)); });
}

EditResult resetEffect(Timeline& tl, const ClipId& clip, const EffectId& effect)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::reset(c.effects, effect); });
}

EditResult renameEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, std::string name)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::rename(c.effects, effect, std::move(name)); });
}

EditResult applyEffectPreset(Timeline& tl, const ClipId& clip, const EffectId& effect, const EffectPreset& preset)
{
    return onChain(tl, clip, [&](Clip& c) { return chain::applyPreset(c.effects, effect, preset); });
}

// ---- transitions ----

namespace {

EditResult checkTransition(const Clip& c, const Transition& t)
{
    if (!isVisual(c.kind) || c.kind == ClipKind::Null) {
        return EditResult::failure("シーンチェンジは映像・画像・テキストのオブジェクトにだけ設定できます");
    }
    const EffectInfo* info = findEffectInfo(t.effect.type);
    if (!info || info->target != EffectTarget::Transition) {
        return EditResult::failure("シーンチェンジの種類が不正です");
    }
    if (t.effect.id.isNull()) {
        return EditResult::failure("シーンチェンジのIDが空です");
    }
    if (t.duration < 1 || t.duration > c.duration) {
        return EditResult::failure("シーンチェンジの長さは 1 フレーム以上、オブジェクトの長さ以下にしてください");
    }
    return EditResult::success();
}

} // namespace

EditResult setTransition(Timeline& tl, const ClipId& clip, std::optional<Transition> transition)
{
    return onChain(tl, clip, [&](Clip& c) {
        if (transition) {
            if (auto r = checkTransition(c, *transition); !r) {
                return r;
            }
            normalizeEffect(transition->effect);
        }
        c.transitionIn = std::move(transition);
        return EditResult::success();
    });
}

EditResult setTransitionDuration(Timeline& tl, const ClipId& clip, std::int64_t frames)
{
    return onChain(tl, clip, [&](Clip& c) {
        if (!c.transitionIn) {
            return EditResult::failure("シーンチェンジが設定されていません");
        }
        Transition t = *c.transitionIn;
        t.duration = frames;
        if (auto r = checkTransition(c, t); !r) {
            return r;
        }
        c.transitionIn = std::move(t);
        return EditResult::success();
    });
}

EditResult setGenerator(Timeline& tl, const ClipId& clip, const std::string& type)
{
    const EffectInfo* info = findEffectInfo(type);
    if (!info || info->target != EffectTarget::Generator) {
        return EditResult::failure("不明なカスタムオブジェクトです");
    }
    return onChain(tl, clip, [&](Clip& c) {
        if (c.kind != ClipKind::Custom) {
            return EditResult::failure("カスタムオブジェクトではありません");
        }
        // An object still named after its old kind takes the new kind's name.
        const EffectInfo* old = c.generator ? findEffectInfo(c.generator->type) : nullptr;
        if (c.name.empty() || (old && c.name == old->name)) {
            c.name = info->name;
        }
        c.generator = makeEffect(*info);
        return EditResult::success();
    });
}

namespace {

template <typename F>
EditResult onGenerator(Timeline& tl, const ClipId& clip, F&& change)
{
    return onChain(tl, clip, [&](Clip& c) {
        if (c.kind != ClipKind::Custom || !c.generator) {
            return EditResult::failure("カスタムオブジェクトではありません");
        }
        // The same checks as effect parameters (one-element chain).
        std::vector<Effect> one{*c.generator};
        if (auto r = change(one); !r) {
            return r;
        }
        c.generator = std::move(one[0]);
        return EditResult::success();
    });
}

} // namespace

EditResult setGeneratorParam(Timeline& tl, const ClipId& clip, const std::string& key, double value)
{
    return onGenerator(tl, clip, [&](std::vector<Effect>& one) { return chain::setParam(one, one[0].id, key, value); });
}

EditResult setGeneratorText(Timeline& tl, const ClipId& clip, const std::string& key, std::string value)
{
    return onGenerator(tl, clip,
                       [&](std::vector<Effect>& one) { return chain::setText(one, one[0].id, key, std::move(value)); });
}

std::optional<Clip> makeCustomClip(const std::string& type, std::int64_t duration)
{
    const EffectInfo* info = findEffectInfo(type);
    if (!info || info->target != EffectTarget::Generator || duration < 1) {
        return std::nullopt;
    }
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Custom;
    c.name = info->name;
    c.duration = duration;
    c.generator = makeEffect(*info);
    return c;
}

EditResult setTransitionParam(Timeline& tl, const ClipId& clip, const std::string& key, double value)
{
    return onChain(tl, clip, [&](Clip& c) {
        if (!c.transitionIn) {
            return EditResult::failure("シーンチェンジが設定されていません");
        }
        // The same checks as effect parameters (one-element chain).
        std::vector<Effect> one{c.transitionIn->effect};
        if (auto r = chain::setParam(one, one[0].id, key, value); !r) {
            return r;
        }
        c.transitionIn->effect = std::move(one[0]);
        return EditResult::success();
    });
}

} // namespace destiny::model::edit
