#include "destiny/model/Animate.h"

#include <algorithm>
#include <cmath>
#include <array>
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
    {param::kZ, "Z", &Transform::z, -1e6, 1e6, false},
    {param::kRotationX, "X回転", &Transform::rotationX, -1e6, 1e6, false},
    {param::kRotationY, "Y回転", &Transform::rotationY, -1e6, 1e6, false},
    {param::kScaleZ, "奥行き（拡大率）", &Transform::scaleZ, 0.0, 100.0, true},
    {param::kAnchorX, "アンカー X", &Transform::anchorX, -1e6, 1e6, false},
    {param::kAnchorY, "アンカー Y", &Transform::anchorY, -1e6, 1e6, false},
    {param::kAnchorZ, "アンカー Z", &Transform::anchorZ, -1e6, 1e6, false},
};
constexpr std::size_t kStandardFieldCount = 6; ///< the first entries; the rest are 3D only

struct CameraField {
    const char* path;
    const char* label;
    double CameraSettings::*member;
    double min;
    double max;
};

constexpr CameraField kCameraFields[] = {
    {param::kCameraX, "カメラ X", &CameraSettings::x, -1e6, 1e6},
    {param::kCameraY, "カメラ Y", &CameraSettings::y, -1e6, 1e6},
    {param::kCameraZ, "カメラ Z", &CameraSettings::z, -1e6, 1e6},
    {param::kCameraRotationX, "カメラ X回転", &CameraSettings::rotationX, -1e6, 1e6},
    {param::kCameraRotationY, "カメラ Y回転", &CameraSettings::rotationY, -1e6, 1e6},
    {param::kCameraRotationZ, "カメラ Z回転", &CameraSettings::rotationZ, -1e6, 1e6},
    {param::kCameraZoom, "ズーム", &CameraSettings::zoom, 0.01, 100.0},
    {param::kCameraFocalLength, "焦点距離（視野角）", &CameraSettings::focalLength, 1.0, 100000.0},
    {param::kCameraTargetX, "注視点 X", &CameraSettings::targetX, -1e6, 1e6},
    {param::kCameraTargetY, "注視点 Y", &CameraSettings::targetY, -1e6, 1e6},
    {param::kCameraTargetZ, "注視点 Z", &CameraSettings::targetZ, -1e6, 1e6},
};

/// Positions whose X, Y and Z move together along one 3D path in
/// Interpolated mode.
constexpr std::array<std::array<const char*, 3>, 4> kSpatialGroups{{
    {param::kX, param::kY, param::kZ},
    {param::kAnchorX, param::kAnchorY, param::kAnchorZ},
    {param::kCameraX, param::kCameraY, param::kCameraZ},
    {param::kCameraTargetX, param::kCameraTargetY, param::kCameraTargetZ},
}};

const std::array<const char*, 3>* spatialGroupOf(std::string_view path)
{
    for (const auto& g : kSpatialGroups) {
        for (const char* p : g) {
            if (path == p) {
                return &g;
            }
        }
    }
    return nullptr;
}

/// Value of the animation `a` of `path` on `clip`: in Interpolated mode, a
/// member of a position moves along the 3D path of all members in that mode.
double evaluate(const Clip& clip, std::string_view path, const Animation& a, double frame)
{
    if (a.motion.mode != MotionMode::Interpolated) {
        return a.valueAt(frame);
    }
    const auto* group = spatialGroupOf(path);
    if (!group) {
        return a.valueAt(frame);
    }
    std::vector<const Animation*> members;
    std::size_t self = 0;
    for (const char* p : *group) {
        const auto it = clip.animations.find(p);
        if (it == clip.animations.end() || it->second.empty() ||
            it->second.motion.mode != MotionMode::Interpolated) {
            continue;
        }
        if (path == p) {
            self = members.size();
        }
        members.push_back(&it->second);
    }
    std::array<double, 3> out{};
    interpolatedPath(members, frame, out.data());
    return out[self];
}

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
    if (isVisual(clip.kind)) {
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
        if (path == param::kPathProgress) {
            Slot s;
            s.info = {param::kPathProgress, "パスの進み具合", 0.0, 100.0, false};
            s.plain = &clip.pathFollow.progress;
            s.plainValue = *s.plain;
            s.map = &clip.animations;
            s.mapKey = param::kPathProgress;
            return s;
        }
    } else if (clip.kind == ClipKind::Camera) {
        for (const auto& f : kCameraFields) {
            if (path == f.path) {
                Slot s;
                s.info = {f.path, f.label, f.min, f.max, false};
                s.plain = &(clip.camera.*(f.member));
                s.plainValue = *s.plain;
                s.map = &clip.animations;
                s.mapKey = f.path;
                return s;
            }
        }
        return std::nullopt;
    } else if (clip.kind == ClipKind::Audio && path == param::kVolume) {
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
    // Effects of the chain and the generator of a custom object.
    std::vector<Effect*> all;
    for (auto& e : clip.effects) {
        all.push_back(&e);
    }
    if (clip.generator) {
        all.push_back(&*clip.generator);
    }
    for (Effect* ep : all) {
        Effect& e = *ep;
        if (e.id != id) {
            continue;
        }
        const EffectInfo* info = findEffectInfo(e.type);
        // `key` is a numeric key: "radius", or "center.x" for a Point component.
        const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr;
        if (!p || !p->keyframeable()) {
            return std::nullopt;
        }
        const bool isY = p->type == EffectParamType::Point && key.size() > 2 && key.compare(key.size() - 2, 2, ".y") == 0;
        const double def = isY ? p->defaultY : p->defaultValue;
        Slot s;
        s.info = {std::string(path), info->name + "：" + p->label, p->min, p->max, false};
        if (p->type == EffectParamType::Point) {
            s.info.label += isY ? " Y" : " X";
        }
        s.plainValue = e.value(key, def);
        if (forWrite) {
            s.plain = &e.params.try_emplace(key, def).first->second;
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

bool isExtendedOnly(std::string_view path) noexcept
{
    for (std::size_t i = kStandardFieldCount; i < std::size(kTransformFields); ++i) {
        if (path == kTransformFields[i].path) {
            return true;
        }
    }
    return false;
}

std::vector<AnimatableInfo> animatableValues(const Clip& clip)
{
    std::vector<AnimatableInfo> out;
    if (isVisual(clip.kind)) {
        const std::size_t count =
            clip.renderMode == RenderMode::Extended ? std::size(kTransformFields) : kStandardFieldCount;
        for (std::size_t i = 0; i < count; ++i) {
            const auto& f = kTransformFields[i];
            out.push_back({f.path, f.label, f.min, f.max, f.minExclusive});
        }
        if (clip.pathFollow.path) {
            out.push_back({param::kPathProgress, "パスの進み具合", 0.0, 100.0, false});
        }
    } else if (clip.kind == ClipKind::Audio) {
        out.push_back({param::kVolume, "音量", 0.0, 4.0, false});
    } else if (clip.kind == ClipKind::Camera) {
        for (const auto& f : kCameraFields) {
            out.push_back({f.path, f.label, f.min, f.max, false});
        }
    }
    std::vector<const Effect*> all;
    if (clip.generator) {
        all.push_back(&*clip.generator); // the custom object's own values first
    }
    for (const auto& e : clip.effects) {
        all.push_back(&e);
    }
    for (const Effect* ep : all) {
        const Effect& e = *ep;
        if (const EffectInfo* info = findEffectInfo(e.type)) {
            for (const auto& p : info->params) {
                if (!p.keyframeable()) {
                    continue;
                }
                const auto keys = p.numericKeys();
                for (std::size_t i = 0; i < keys.size(); ++i) {
                    std::string label = info->name + "：" + p.label;
                    if (p.type == EffectParamType::Point) {
                        label += i == 0 ? " X" : " Y";
                    }
                    out.push_back({param::effect(e.id, keys[i]), label, p.min, p.max, false});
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
        return evaluate(clip, path, *a, localFrame);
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
            t.*(f.member) = evaluate(clip, f.path, it->second, localFrame);
        }
    }
    // Keep evaluated values valid even between extreme keyframes.
    t.scaleX = std::clamp(t.scaleX, 1e-6, 100.0);
    t.scaleY = std::clamp(t.scaleY, 1e-6, 100.0);
    t.scaleZ = std::clamp(t.scaleZ, 1e-6, 100.0);
    t.opacity = std::clamp(t.opacity, 0.0, 1.0);
    return t;
}

CameraSettings cameraSettingsAt(const Clip& clip, double localFrame)
{
    CameraSettings c = clip.camera;
    if (clip.animations.empty()) {
        return c;
    }
    for (const auto& f : kCameraFields) {
        const auto it = clip.animations.find(f.path);
        if (it != clip.animations.end() && !it->second.empty()) {
            c.*(f.member) = std::clamp(evaluate(clip, f.path, it->second, localFrame), f.min, f.max);
        }
    }
    return c;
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
        if (const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr) {
            v = std::clamp(v, p->min, p->max);
            if (p->type == EffectParamType::Integer) {
                v = std::round(v); // integers step between keyframes
            }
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
    if (clip.generator) {
        collect(clip.generator->animations);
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
    if (clip.generator) {
        for (auto& [k, a] : clip.generator->animations) {
            a.shift(delta);
        }
    }
    for (MotionTrack& t : clip.motionTracks) { // tracked points stay with the content too
        std::map<std::int64_t, TrackPoint> moved;
        for (const auto& [f, p] : t.points) {
            moved[f + delta] = p;
        }
        t.points = std::move(moved);
    }
}

namespace {

/// Motion for a value that starts moving: the one of the other axes of its
/// position, so X, Y and Z keep moving together.
Motion groupMotion(const Clip& clip, std::string_view path)
{
    if (const auto* group = spatialGroupOf(path)) {
        for (const char* p : *group) {
            const auto it = clip.animations.find(p);
            if (p != path && it != clip.animations.end() && !it->second.empty()) {
                return it->second.motion;
            }
        }
    }
    return {};
}

} // namespace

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
    const bool fresh = !animationIn(s);
    Animation& a = (*s.map)[s.mapKey];
    if (fresh) {
        a.motion = groupMotion(*c, path);
    }
    a.set(key);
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
    const double value = valueAt(*c, path, static_cast<double>(atFrame));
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
        k.bezier = existing->bezier;
    } else if (const auto prev = a->previous(localFrame)) {
        k.interp = a->find(*prev)->interp; // splitting a segment keeps its curve
        k.bezier = a->find(*prev)->bezier;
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
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトには配置の設定がありません");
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

EditResult applyCameraAt(Timeline& tl, const ClipId& id, std::int64_t localFrame, const CameraSettings& camera)
{
    const Clip* c = tl.findClip(id);
    if (!c) {
        return EditResult::failure("クリップが見つかりません");
    }
    if (c->kind != ClipKind::Camera) {
        return EditResult::failure("カメラ制御のオブジェクトではありません");
    }
    if (auto err = checkCamera(camera); !err.empty()) {
        return EditResult::failure(err);
    }
    const CameraSettings now = cameraSettingsAt(*c, static_cast<double>(localFrame));
    Timeline next = tl;
    for (const auto& f : kCameraFields) {
        const double v = camera.*(f.member);
        if (std::abs(v - now.*(f.member)) <= 1e-12) {
            continue;
        }
        if (auto r = setValueAt(next, id, f.path, localFrame, v); !r) {
            return r;
        }
    }
    if (camera.useTarget != now.useTarget || camera.targetLayers != now.targetLayers) {
        CameraSettings plain = next.findClip(id)->camera;
        plain.useTarget = camera.useTarget;
        plain.targetLayers = camera.targetLayers;
        if (auto r = setCamera(next, id, plain); !r) {
            return r;
        }
    }
    tl = std::move(next);
    return EditResult::success();
}

EditResult setKeyframeBezier(Timeline& tl, const ClipId& id, const std::string& path, std::int64_t frame,
                             const BezierHandles& handles)
{
    if (!validBezier(handles)) {
        return EditResult::failure("ベジェ曲線の制御点は、横（時間）を 0〜1、縦を -2〜3 で指定してください");
    }
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    Animation* a = animationIn(s);
    if (!a || !a->find(frame)) {
        return EditResult::failure("キーフレームが見つかりません");
    }
    Keyframe k = *a->find(frame);
    k.interp = Interpolation::Bezier;
    k.bezier = handles;
    a->set(k);
    return EditResult::success();
}

EditResult setMotion(Timeline& tl, const ClipId& id, const std::string& path, const Motion& motion)
{
    if (!validMotion(motion)) {
        return EditResult::failure("移動方法の設定が範囲外です（間隔は 1〜100000 フレーム）");
    }
    Clip* c = nullptr;
    Slot s;
    if (auto r = editableSlot(tl, id, path, &c, &s); !r) {
        return r;
    }
    std::vector<std::string> paths{path};
    if (const auto* group = spatialGroupOf(path)) {
        for (const char* p : *group) {
            if (p != path && c->animations.contains(p)) {
                paths.emplace_back(p); // the other axes that move: one path in 3D
            }
        }
    }
    for (const auto& p : paths) {
        Slot slot;
        if (auto r = editableSlot(tl, id, p, &c, &slot); !r) {
            return r;
        }
        Animation* a = animationIn(slot);
        if (!a) {
            // Not moving yet: from the start to the end of the object, both at
            // the current value (move the end point to set where it goes).
            const double v = slot.plainValue;
            Animation fresh;
            fresh.set(Keyframe{0, v, Interpolation::Linear});
            if (c->duration > 1) {
                fresh.set(Keyframe{c->duration - 1, v, Interpolation::Linear});
            }
            a = &((*slot.map)[slot.mapKey] = std::move(fresh));
        }
        a->motion = motion;
    }
    return EditResult::success();
}

} // namespace edit

std::vector<std::string> spatialGroup(std::string_view path)
{
    std::vector<std::string> out;
    if (const auto* g = spatialGroupOf(path)) {
        out.assign(g->begin(), g->end());
    }
    return out;
}

} // namespace destiny::model
