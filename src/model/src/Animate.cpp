#include "destiny/model/Animate.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace destiny::model {

namespace {

constexpr std::string_view kEffectPrefix = "effect.";

/// Mutable view of one animatable value.
struct Slot {
    AnimatableInfo info;
    double* plain = nullptr;  ///< value used without keyframes (write access; null when read-only)
    double plainValue = 0.0;  ///< its current value
    std::map<std::string, Animation>* map = nullptr; ///< where its animation lives
    std::string mapKey;
};

struct TransformField {
    const char* path;
    const char* label;
    double Transform::*member;
    double min;
    double max;
    bool minExclusive;
};

constexpr TransformField kTransformFields[] = {
    {param::kX, "X", &Transform::x, -1e6, 1e6, false},
    {param::kY, "Y", &Transform::y, -1e6, 1e6, false},
    {param::kScaleX, "幅（拡大率）", &Transform::scaleX, 0.0, 100.0, true},
    {param::kScaleY, "高さ（拡大率）", &Transform::scaleY, 0.0, 100.0, true},
    {param::kRotation, "回転", &Transform::rotation, -1e6, 1e6, false},
    {param::kOpacity, "透明度", &Transform::opacity, 0.0, 1.0, false},
};

/// Splits "effect.<id>.<key>"; the id is a 36 character UUID.
bool splitEffectPath(std::string_view path, EffectId* id, std::string* key)
{
    if (path.substr(0, kEffectPrefix.size()) != kEffectPrefix) {
        return false;
    }
    path.remove_prefix(kEffectPrefix.size());
    const auto dot = path.find('.');
    if (dot == std::string_view::npos) {
        return false;
    }
    const auto parsed = Uuid::parse(path.substr(0, dot));
    if (!parsed) {
        return false;
    }
    *id = *parsed;
    *key = std::string(path.substr(dot + 1));
    return !key->empty();
}

/// Resolves a path on a clip. Works for const and non-const clips (the
/// pointers are only written through by the non-const callers).
std::optional<Slot> resolve(Clip& clip, std::string_view path, bool forWrite)
{
    if (clip.kind != ClipKind::Audio) {
        for (const auto& f : kTransformFields) {
            if (path == f.path) {
                Slot s;
                s.info = {f.path, f.label, f.min, f.max, f.minExclusive};
                s.plain = &(clip.transform.*(f.member));
                s.plainValue = *s.plain;
                s.map = &clip.animations;
                s.mapKey = f.path;
                return s;
            }
        }
    } else if (path == param::kVolume) {
        Slot s;
        s.info = {param::kVolume, "音量", 0.0, 4.0, false};
        s.plain = &clip.volume;
        s.plainValue = clip.volume;
        s.map = &clip.animations;
        s.mapKey = param::kVolume;
        return s;
    }
    EffectId id;
    std::string key;
    if (!splitEffectPath(path, &id, &key)) {
        return std::nullopt;
    }
    for (auto& e : clip.effects) {
        if (e.id != id) {
            continue;
        }
        const EffectInfo* info = findEffectInfo(e.type);
        const EffectParamInfo* p = info ? info->param(key) : nullptr;
        if (!p || p->type != EffectParamType::Number) {
            return std::nullopt;
        }
        Slot s;
        s.info = {std::string(path), info->name + "：" + p->label, p->min, p->max, false};
        s.plainValue = e.value(key, p->defaultValue);
        if (forWrite) {
            s.plain = &e.params.try_emplace(key, p->defaultValue).first->second;
        }
        s.map = &e.animations;
        s.mapKey = key;
        return s;
    }
    return std::nullopt;
}

std::optional<Slot> resolveConst(const Clip& clip, std::string_view path)
{
    // forWrite=false never modifies the clip; the pointers are not used.
    return resolve(const_cast<Clip&>(clip), path, false);
}

bool inRange(const AnimatableInfo& info, double v)
{
    if (!std::isfinite(v) || v > info.max) {
        return false;
    }
    return info.minExclusive ? v > info.min : v >= info.min;
}

EditResult rangeError(const AnimatableInfo& info)
{
    return EditResult::failure(info.label + " が範囲外です");
}

Animation* animationIn(const Slot& s)
{
    const auto it = s.map->find(s.mapKey);
    return it == s.map->end() || it->second.empty() ? nullptr : &it->second;
}

EditResult editableClip(Timeline& tl, const ClipId& id, Clip** out)
{
    const auto loc = tl.locate(id);
    if (!loc) {
        return EditResult::failure("クリップが見つかりません");
    }
    Track& t = tl.tracks[loc->track];
    if (t.locked) {
        return EditResult::failure("トラック「" + t.name + "」はロックされています");
    }
    *out = &t.clips[loc->index];
    return EditResult::success();
}

EditResult editableSlot(Timeline& tl, const ClipId& id, std::string_view path, Clip** clip, Slot* slot)
{
    if (auto r = editableClip(tl, id, clip); !r) {
        return r;
    }
    auto s = resolve(**clip, path, true);
    if (!s) {
        return EditResult::failure("この値はアニメーションにできません");
    }
    *slot = std::move(*s);
    return EditResult::success();
}

} // namespace

std::string param::effect(const EffectId& effect, std::string_view key)
{
    return std::string(kEffectPrefix) + effect.toString() + "." + std::string(key);
}

std::vector<AnimatableInfo> animatableValues(const Clip& clip)
{
    std::vector<AnimatableInfo> out;
    if (clip.kind != ClipKind::Audio) {
        for (const auto& f : kTransformFields) {
            out.push_back({f.path, f.label, f.min, f.max, f.minExclusive});
        }
    } else {
        out.push_back({param::kVolume, "音量", 0.0, 4.0, false});
    }
    for (const auto& e : clip.effects) {
        if (const EffectInfo* info = findEffectInfo(e.type)) {
            for (const auto& p : info->params) {
                if (p.type == EffectParamType::Number) {
                    out.push_back({param::effect(e.id, p.key), info->name + "：" + p.label, p.min, p.max, false});
                }
            }
        }
    }
    return out;
}

std::optional<AnimatableInfo> animatableInfo(const Clip& clip, std::string_view path)
{
    const auto s = resolveConst(clip, path);
    return s ? std::optional<AnimatableInfo>(s->info) : std::nullopt;
}

const Animation* animationOf(const Clip& clip, std::string_view path)
{
    const auto s = resolveConst(clip, path);
    return s ? animationIn(*s) : nullptr;
}

double valueAt(const Clip& clip, std::string_view path, double localFrame)
{
    const auto s = resolveConst(clip, path);
    if (!s) {
        return 0.0;
    }
    if (const Animation* a = animationIn(*s)) {
        return a->valueAt(localFrame);
    }
    return s->plainValue;
}

Transform transformAt(const Clip& clip, double localFrame)
{
    Transform t = clip.transform;
    if (clip.animations.empty()) {
        return t;
    }
    for (const auto& f : kTransformFields) {
        const auto it = clip.animations.find(f.path);
        if (it != clip.animations.end() && !it->second.empty()) {
            t.*(f.member) = it->second.valueAt(localFrame);
        }
    }
    // Keep evaluated values valid even between extreme keyframes.
    t.scaleX = std::clamp(t.scaleX, 1e-6, 100.0);
    t.scaleY = std::clamp(t.scaleY, 1e-6, 100.0);
    t.opacity = std::clamp(t.opacity, 0.0, 1.0);
    return t;
}

double volumeAt(const Clip& clip, double localFrame)
{
    const auto it = clip.animations.find(param::kVolume);
    if (it == clip.animations.end() || it->second.empty()) {
        return clip.volume;
    }
    return std::clamp(it->second.valueAt(localFrame), 0.0, 4.0);
}

Effect effectAt(const Effect& effect, double localFrame)
{
    Effect e = effect;
    if (e.animations.empty()) {
        return e;
    }
    const EffectInfo* info = findEffectInfo(e.type);
    for (const auto& [key, anim] : effect.animations) {
        if (anim.empty()) {
            continue;
        }
        double v = anim.valueAt(localFrame);
        if (const EffectParamInfo* p = info ? info->param(key) : nullptr) {
            v = std::clamp(v, p->min, p->max);
        }
        e.params[key] = v;
    }
    return e;
}

std::vector<std::int64_t> keyframeFrames(const Clip& clip)
{
    std::set<std::int64_t> frames;
    auto collect = [&](const std::map<std::string, Animation>& m) {
        for (const auto& [k, a] : m) {
            for (const auto& key : a.keys) {
                frames.insert(key.frame);
            }
        }
    };
    collect(clip.animations);
    for (const auto& e : clip.effects) {
        collect(e.animations);
    }
    return {frames.begin(), frames.end()};
}

void shiftKeyframes(Clip& clip, std::int64_t delta)
{
    if (delta == 0) {
        return;
    }
    for (auto& [k, a] : clip.animations) {
        a.shift(delta);
    }
    for (auto& e : clip.effects) {
        for (auto& [k, a] : e.animations) {
            a.shift(delta);
        }
    }
}

namespace edit {

EditResult setKeyframe(Timeline& tl, const ClipId& id, const std::string& path, const Keyframe& key)
{
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    if (!inRange(s.info, key.value)) {
        return rangeError(s.info);
    }
    (*s.map)[s.mapKey].set(key);
    return EditResult::success();
}

EditResult removeKeyframe(Timeline& tl, const ClipId& id, const std::string& path, std::int64_t frame)
{
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    Animation* a = animationIn(s);
    const Keyframe* k = a ? a->find(frame) : nullptr;
    if (!k) {
        return EditResult::failure("キーフレームがありません");
    }
    const double value = k->value;
    a->remove(frame);
    if (a->empty()) {
        s.map->erase(s.mapKey);
        *s.plain = value;
    }
    return EditResult::success();
}

EditResult setKeyframeInterpolation(Timeline& tl, const ClipId& id, const std::string& path, std::int64_t frame,
                                    Interpolation interp)
{
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    Animation* a = animationIn(s);
    const Keyframe* k = a ? a->find(frame) : nullptr;
    if (!k) {
        return EditResult::failure("キーフレームがありません");
    }
    Keyframe changed = *k;
    changed.interp = interp;
    a->set(changed);
    return EditResult::success();
}

EditResult clearAnimation(Timeline& tl, const ClipId& id, const std::string& path, std::int64_t atFrame)
{
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    Animation* a = animationIn(s);
    if (!a) {
        return EditResult::failure("アニメーションがありません");
    }
    const double value = a->valueAt(static_cast<double>(atFrame));
    s.map->erase(s.mapKey);
    *s.plain = std::clamp(value, s.info.min, s.info.max);
    if (s.info.minExclusive && *s.plain <= s.info.min) {
        *s.plain = 1e-6;
    }
    return EditResult::success();
}

EditResult setValueAt(Timeline& tl, const ClipId& id, const std::string& path, std::int64_t localFrame, double value)
{
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    if (!inRange(s.info, value)) {
        return rangeError(s.info);
    }
    Animation* a = animationIn(s);
    if (!a) {
        *s.plain = value;
        return EditResult::success();
    }
    Keyframe k{localFrame, value, Interpolation::Linear};
    if (const Keyframe* existing = a->find(localFrame)) {
        k.interp = existing->interp;
    } else if (const auto prev = a->previous(localFrame)) {
        k.interp = a->find(*prev)->interp; // splitting a segment keeps its curve
    }
    a->set(k);
    return EditResult::success();
}

EditResult applyTransformAt(Timeline& tl, const ClipId& id, std::int64_t localFrame, const Transform& t)
{
    const Clip* c = tl.findClip(id);
    if (!c) {
        return EditResult::failure("クリップが見つかりません");
    }
    if (c->kind == ClipKind::Audio) {
        return EditResult::failure("音声クリップには配置の設定がありません");
    }
    const Transform now = transformAt(*c, static_cast<double>(localFrame));
    Timeline next = tl;
    for (const auto& f : kTransformFields) {
        const double v = t.*(f.member);
        if (std::abs(v - now.*(f.member)) <= 1e-12) {
            continue;
        }
        if (auto r = setValueAt(next, id, f.path, localFrame, v); !r) {
            return r;
        }
    }
    tl = std::move(next);
    return EditResult::success();
}

} // namespace edit

} // namespace destiny::model
