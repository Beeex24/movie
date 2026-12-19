#include "CameraNavigation.h"

#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Space3D.h"

#include <algorithm>
#include <cmath>

namespace destiny::ui {

namespace {

using render::Vec3;

constexpr double kPi = 3.14159265358979323846;

Vec3 eyeOf(const model::CameraSettings& c)
{
    return {c.x, c.y, c.z};
}

Vec3 targetOf(const model::CameraSettings& c)
{
    return {c.targetX, c.targetY, c.targetZ};
}

/// The camera's right, down and forward directions in the world.
struct Axes {
    Vec3 right;
    Vec3 down;
    Vec3 forward;
};

Axes axesOf(const model::CameraSettings& c)
{
    const render::Mat4 view = render::cameraViewFor(c, 1.0, 2, 2).view;
    return {{view.at(0, 0), view.at(0, 1), view.at(0, 2)},
            {view.at(1, 0), view.at(1, 1), view.at(1, 2)},
            {view.at(2, 0), view.at(2, 1), view.at(2, 2)}};
}

/// Distance to what the camera is looking at: the target, or the screen
/// plane (Z = 0) along the viewing direction; at least 1.
double focusDistance(const model::CameraSettings& c)
{
    if (c.useTarget) {
        const double d = render::length(targetOf(c) - eyeOf(c));
        if (d > 1e-6) {
            return d;
        }
    }
    const double d = render::dot(Vec3{} - eyeOf(c), axesOf(c).forward);
    return d >= 1.0 ? d : 1024.0;
}

double round3(double v)
{
    return std::round(v * 1000.0) / 1000.0;
}

void setEye(model::CameraSettings& c, const Vec3& e)
{
    c.x = std::clamp(round3(e.x), -1e6, 1e6);
    c.y = std::clamp(round3(e.y), -1e6, 1e6);
    c.z = std::clamp(round3(e.z), -1e6, 1e6);
}

} // namespace

model::CameraSettings turnCamera(const model::CameraSettings& start, double dx, double dy)
{
    model::CameraSettings c = start;
    if (!start.useTarget || render::length(targetOf(start) - eyeOf(start)) < 1e-6) {
        // Look around: right turns right, up looks up.
        c.rotationY = round3(start.rotationY + dx * kCameraTurnPerPixel);
        c.rotationX = std::clamp(round3(start.rotationX - dy * kCameraTurnPerPixel), -1e6, 1e6);
        return c;
    }
    // Orbit around the target on a sphere: yaw around world Y, elevation
    // (above the target is negative Y) kept within ±89° so the view never flips.
    const Vec3 offset = eyeOf(start) - targetOf(start);
    const double r = render::length(offset);
    double yaw = std::atan2(offset.x, offset.z);
    double elevation = std::asin(std::clamp(-offset.y / r, -1.0, 1.0));
    yaw -= dx * kCameraTurnPerPixel * kPi / 180.0;
    elevation = std::clamp(elevation + dy * kCameraTurnPerPixel * kPi / 180.0, -89.0 * kPi / 180.0, 89.0 * kPi / 180.0);
    const Vec3 moved{r * std::cos(elevation) * std::sin(yaw), -r * std::sin(elevation),
                     r * std::cos(elevation) * std::cos(yaw)};
    setEye(c, targetOf(start) + moved);
    return c;
}

model::CameraSettings panCamera(const model::CameraSettings& start, double dx, double dy, double canvasScale)
{
    model::CameraSettings c = start;
    const Axes a = axesOf(start);
    // Project pixels per canvas pixel at the focus distance.
    const double unit = focusDistance(start) / std::max(1e-9, start.focalLength * start.zoom * canvasScale);
    const Vec3 move = (a.right * dx + a.down * dy) * (-unit); // the scene follows the mouse
    setEye(c, eyeOf(start) + move);
    if (start.useTarget) {
        const Vec3 t = targetOf(start) + move;
        c.targetX = std::clamp(round3(t.x), -1e6, 1e6);
        c.targetY = std::clamp(round3(t.y), -1e6, 1e6);
        c.targetZ = std::clamp(round3(t.z), -1e6, 1e6);
    }
    return c;
}

model::CameraSettings zoomCamera(const model::CameraSettings& start, double steps)
{
    model::CameraSettings c = start;
    c.zoom = std::clamp(std::round(start.zoom * std::pow(1.1, steps) * 10000.0) / 10000.0,
                        model::edit::kMinCameraZoom, model::edit::kMaxCameraZoom);
    return c;
}

model::CameraSettings dollyCamera(const model::CameraSettings& start, double steps)
{
    model::CameraSettings c = start;
    const double distance = focusDistance(start);
    double move = distance * 0.1 * steps;
    if (start.useTarget) {
        move = std::min(move, distance - 10.0); // stop short of the target
    }
    setEye(c, eyeOf(start) + axesOf(start).forward * move);
    return c;
}

model::CameraSettings resetCamera(const model::CameraSettings& current)
{
    model::CameraSettings c;
    c.targetLayers = current.targetLayers;
    return c;
}

} // namespace destiny::ui
