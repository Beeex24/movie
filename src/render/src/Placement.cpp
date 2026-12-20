#include "destiny/render/Placement.h"

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/render/Expression.h"
#include "destiny/render/ShapeGeometry.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace destiny::render {

using namespace destiny::model;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxDepth = 32;

struct TransformPath {
    const char* path;
    double Transform::*member;
};
constexpr TransformPath kTransformPaths[] = {
    {param::kX, &Transform::x},           {param::kY, &Transform::y},
    {param::kScaleX, &Transform::scaleX}, {param::kScaleY, &Transform::scaleY},
    {param::kRotation, &Transform::rotation}, {param::kOpacity, &Transform::opacity},
    {param::kZ, &Transform::z},           {param::kRotationX, &Transform::rotationX},
    {param::kRotationY, &Transform::rotationY}, {param::kScaleZ, &Transform::scaleZ},
    {param::kAnchorX, &Transform::anchorX}, {param::kAnchorY, &Transform::anchorY},
    {param::kAnchorZ, &Transform::anchorZ},
};

struct CameraPath {
    const char* path;
    double CameraSettings::*member;
    double min, max;
};
constexpr CameraPath kCameraPaths[] = {
    {param::kCameraX, &CameraSettings::x, -1e6, 1e6},
    {param::kCameraY, &CameraSettings::y, -1e6, 1e6},
    {param::kCameraZ, &CameraSettings::z, -1e6, 1e6},
    {param::kCameraRotationX, &CameraSettings::rotationX, -1e6, 1e6},
    {param::kCameraRotationY, &CameraSettings::rotationY, -1e6, 1e6},
    {param::kCameraRotationZ, &CameraSettings::rotationZ, -1e6, 1e6},
    {param::kCameraZoom, &CameraSettings::zoom, 0.01, 100.0},
    {param::kCameraFocalLength, &CameraSettings::focalLength, 1.0, 100000.0},
    {param::kCameraTargetX, &CameraSettings::targetX, -1e6, 1e6},
    {param::kCameraTargetY, &CameraSettings::targetY, -1e6, 1e6},
    {param::kCameraTargetZ, &CameraSettings::targetZ, -1e6, 1e6},
};

double clampLocal(const Clip& clip, double local)
{
    return std::clamp(local, 0.0, static_cast<double>(std::max<std::int64_t>(0, clip.duration - 1)));
}

void clampTransform(Transform& t)
{
    t.scaleX = std::clamp(t.scaleX, 1e-6, 100.0);
    t.scaleY = std::clamp(t.scaleY, 1e-6, 100.0);
    t.scaleZ = std::clamp(t.scaleZ, 1e-6, 100.0);
    t.opacity = std::clamp(t.opacity, 0.0, 1.0);
}

/// (x, y) turned by `degrees` clockwise on screen.
void turn(double degrees, double& x, double& y)
{
    const double r = degrees * kPi / 180.0;
    const double nx = x * std::cos(r) - y * std::sin(r);
    const double ny = x * std::sin(r) + y * std::cos(r);
    x = nx;
    y = ny;
}

Transform world(const Timeline& tl, const Clip& clip, std::int64_t frame, double fps, int depth);

/// The parent's placement, or nothing (none, missing, loop, too deep).
std::optional<Transform> parentWorld(const Timeline& tl, const Clip& clip, std::int64_t frame, double fps, int depth)
{
    if (!clip.parent || depth >= kMaxDepth) {
        return std::nullopt;
    }
    const Clip* p = tl.findClip(*clip.parent);
    if (!p || p->id == clip.id || !isVisual(p->kind)) {
        return std::nullopt;
    }
    return world(tl, *p, frame, fps, depth + 1);
}

/// Position and direction on screen of the followed path, or nothing.
std::optional<std::array<double, 3>> pathPosition(const Timeline& tl, const Clip& clip, double progress,
                                                  std::int64_t frame, double fps, int depth)
{
    if (!clip.pathFollow.path || depth >= kMaxDepth) {
        return std::nullopt;
    }
    const Clip* shape = tl.findClip(*clip.pathFollow.path);
    if (!shape || shape->id == clip.id || !shape->generator || shape->generator->type != effect_type::kShape) {
        return std::nullopt;
    }
    const double local = clampLocal(*shape, static_cast<double>(frame - shape->start));
    const Effect values = expressedEffect(*shape, effectAt(*shape->generator, local), local, fps);
    const ShapePath outline = shapeOutline(values);
    if (outline.points.empty()) {
        return std::nullopt;
    }
    const PathPoint pp = pointAlong(outline, progress / 100.0);
    const Transform sw = world(tl, *shape, frame, fps, depth + 1);
    double x = pp.x * sw.scaleX, y = pp.y * sw.scaleY;
    turn(sw.rotation, x, y);
    // The direction through the same scale and rotation.
    double dx = std::cos(pp.angle * kPi / 180.0) * sw.scaleX, dy = std::sin(pp.angle * kPi / 180.0) * sw.scaleY;
    turn(sw.rotation, dx, dy);
    return std::array<double, 3>{sw.x + x, sw.y + y, std::atan2(dy, dx) * 180.0 / kPi};
}

Transform world(const Timeline& tl, const Clip& clip, std::int64_t frame, double fps, int depth)
{
    // The object itself may be drawn past its end (a scene change's outgoing
    // picture): its own values continue; parents and paths hold their ends.
    const auto own = static_cast<double>(frame - clip.start);
    const double local = depth == 0 ? own : clampLocal(clip, own);
    Transform t = localTransformAt(clip, local, fps);
    if (clip.pathFollow.path) {
        const double progress = std::clamp(
            expressedValue(clip, param::kPathProgress, valueAt(clip, param::kPathProgress, local), local, fps), 0.0,
            100.0);
        if (const auto p = pathPosition(tl, clip, progress, frame, fps, depth)) {
            t.x += (*p)[0]; // own X / Y: an offset from the point on the path
            t.y += (*p)[1];
            if (clip.pathFollow.orient) {
                t.rotation += (*p)[2];
            }
            return t;
        }
    }
    if (const auto pw = parentWorld(tl, clip, frame, fps, depth)) {
        double x = t.x * pw->scaleX, y = t.y * pw->scaleY;
        turn(pw->rotation, x, y);
        t.x = pw->x + x;
        t.y = pw->y + y;
        t.z = pw->z + t.z * pw->scaleZ;
        t.rotation += pw->rotation;
        t.rotationX += pw->rotationX;
        t.rotationY += pw->rotationY;
        t.scaleX *= pw->scaleX;
        t.scaleY *= pw->scaleY;
        t.scaleZ *= pw->scaleZ;
        clampTransform(t);
    }
    return t;
}

ExpressionInput inputFor(const Clip& clip, const std::string& path, double base, double local, double fps)
{
    ExpressionInput in;
    in.value = base;
    in.localFrame = local;
    in.fps = fps > 0 ? fps : 30.0;
    in.durationFrames = static_cast<double>(clip.duration);
    in.seed = expressionSeed(std::hash<Uuid>{}(clip.id), path);
    const Animation* a = animationOf(clip, path);
    if (a && !a->empty()) {
        in.keyRange = std::pair<double, double>{static_cast<double>(a->keys.front().frame),
                                                static_cast<double>(a->keys.back().frame)};
    }
    in.valueAtFrame = [&clip, path](double f) { return valueAt(clip, path, f); };
    in.other = [&clip, local](const std::string& other) -> std::optional<double> {
        if (!animatableInfo(clip, other)) {
            return std::nullopt;
        }
        return valueAt(clip, other, local);
    };
    return in;
}

} // namespace

double expressedValue(const Clip& clip, const std::string& path, double base, double localFrame, double fps,
                      std::string* error)
{
    const auto it = clip.expressions.find(path);
    if (it == clip.expressions.end()) {
        if (error) {
            error->clear();
        }
        return base;
    }
    const ExpressionResult r = runExpression(it->second, inputFor(clip, path, base, localFrame, fps));
    if (error) {
        *error = r.error;
    }
    return r.value;
}

Transform localTransformAt(const Clip& clip, double localFrame, double fps)
{
    Transform t = transformAt(clip, localFrame);
    if (clip.expressions.empty()) {
        return t;
    }
    for (const auto& f : kTransformPaths) {
        if (clip.expressions.count(f.path) != 0) {
            t.*(f.member) = expressedValue(clip, f.path, t.*(f.member), localFrame, fps);
        }
    }
    clampTransform(t);
    return t;
}

CameraSettings localCameraAt(const Clip& clip, double localFrame, double fps)
{
    CameraSettings c = cameraSettingsAt(clip, localFrame);
    if (clip.expressions.empty()) {
        return c;
    }
    for (const auto& f : kCameraPaths) {
        if (clip.expressions.count(f.path) != 0) {
            c.*(f.member) = std::clamp(expressedValue(clip, f.path, c.*(f.member), localFrame, fps), f.min, f.max);
        }
    }
    return c;
}

Transform worldTransformAt(const Timeline& timeline, const Clip& clip, std::int64_t frame, double fps)
{
    return world(timeline, clip, frame, fps, 0);
}

Transform parentTransformAt(const Timeline& timeline, const Clip& clip, std::int64_t frame, double fps)
{
    if (clip.pathFollow.path) {
        return Transform{}; // on a path the own X / Y are screen offsets
    }
    return parentWorld(timeline, clip, frame, fps, 0).value_or(Transform{});
}

Effect expressedEffect(const Clip& clip, const Effect& evaluated, double localFrame, double fps)
{
    if (clip.expressions.empty()) {
        return evaluated;
    }
    Effect e = evaluated;
    const std::string prefix = param::effect(e.id, "");
    const EffectInfo* info = findEffectInfo(e.type);
    for (const auto& [path, code] : clip.expressions) {
        if (path.compare(0, prefix.size(), prefix) != 0) {
            continue;
        }
        const std::string key = path.substr(prefix.size());
        const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr;
        if (!p) {
            continue;
        }
        double v = expressedValue(clip, path, e.value(key, p->type == EffectParamType::Point && key.ends_with(".y")
                                                               ? p->defaultY
                                                               : p->defaultValue),
                                  localFrame, fps);
        v = std::clamp(v, p->min, p->max);
        if (p->type == EffectParamType::Integer || p->type == EffectParamType::Choice ||
            p->type == EffectParamType::Bool) {
            v = std::round(v);
        }
        e.params[key] = v;
    }
    return e;
}

} // namespace destiny::render
