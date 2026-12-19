#include "Gizmo.h"

#include <algorithm>
#include <cmath>

namespace destiny::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRingSegments = 64;

const QColor kAxisColors[3] = {QColor(0xE5, 0x48, 0x4D), QColor(0x4C, 0xC3, 0x5F), QColor(0x3D, 0x8B, 0xF2)};

std::optional<QPointF> screenOf(const render::Placement3D& pl, const render::Vec3& world)
{
    const auto p = render::projectPoint(pl.projection, pl.view.transformPoint(world));
    if (!p) {
        return std::nullopt;
    }
    return QPointF((*p)[0], (*p)[1]);
}

double length(const QPointF& v)
{
    return std::hypot(v.x(), v.y());
}

double dot(const QPointF& a, const QPointF& b)
{
    return a.x() * b.x() + a.y() * b.y();
}

double distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const QPointF ab = b - a;
    const double l2 = dot(ab, ab);
    const double t = l2 > 0 ? std::clamp(dot(p - a, ab) / l2, 0.0, 1.0) : 0.0;
    return length(p - (a + ab * t));
}

/// Axes of a mode in world space (unit vectors).
std::array<render::Vec3, 3> axesFor(GizmoMode mode, const model::Transform& t)
{
    switch (mode) {
    case GizmoMode::Move: return {render::Vec3{1, 0, 0}, render::Vec3{0, 1, 0}, render::Vec3{0, 0, 1}};
    case GizmoMode::Scale: {
        const render::Mat4 r = render::objectRotation(t);
        return {r.transformVector({1, 0, 0}), r.transformVector({0, 1, 0}), r.transformVector({0, 0, 1})};
    }
    case GizmoMode::Rotate: {
        // R = Rz * Ry * Rx: changing X turns around Rz*Ry*ex, Y around Rz*ey, Z around ez.
        const render::Mat4 rz = render::Mat4::rotationZ(t.rotation);
        const render::Mat4 rzy = rz * render::Mat4::rotationY(t.rotationY);
        return {rzy.transformVector({1, 0, 0}), rz.transformVector({0, 1, 0}), render::Vec3{0, 0, 1}};
    }
    }
    return {};
}

double& valueOf(model::Transform& t, GizmoMode mode, GizmoAxis axis)
{
    const int i = static_cast<int>(axis);
    switch (mode) {
    case GizmoMode::Move: return i == 0 ? t.x : (i == 1 ? t.y : t.z);
    case GizmoMode::Rotate: return i == 0 ? t.rotationX : (i == 1 ? t.rotationY : t.rotation);
    case GizmoMode::Scale: return i == 0 ? t.scaleX : (i == 1 ? t.scaleY : t.scaleZ);
    }
    return t.x;
}

} // namespace

std::optional<GizmoGeometry> buildGizmo(GizmoMode mode, const render::Placement3D& placement,
                                        const model::Transform& t, double size)
{
    const render::Vec3 p = placement.position;
    const auto origin = screenOf(placement, p);
    const double perUnit = render::depthScale(placement); // canvas px per world unit at the position
    if (!origin || !(perUnit > 0.0)) {
        return std::nullopt;
    }
    const double worldLength = size / perUnit;
    GizmoGeometry g;
    g.mode = mode;
    g.origin = *origin;
    const auto axes = axesFor(mode, t);
    for (int i = 0; i < 3; ++i) {
        GizmoHandle h;
        h.axis = static_cast<GizmoAxis>(i);
        h.color = kAxisColors[i];
        const render::Vec3& a = axes[static_cast<std::size_t>(i)];
        h.axisDepth = placement.view.transformVector(a).z;
        if (mode == GizmoMode::Rotate) {
            // A ring around the axis: two unit vectors perpendicular to it.
            const render::Vec3 helper = std::abs(a.y) < 0.9 ? render::Vec3{0, 1, 0} : render::Vec3{1, 0, 0};
            const render::Vec3 u = *render::normalized(render::cross(a, helper));
            const render::Vec3 v = render::cross(a, u);
            bool ok = true;
            for (int k = 0; k < kRingSegments && ok; ++k) {
                const double th = 2.0 * kPi * k / kRingSegments;
                const auto s = screenOf(placement, p + (u * std::cos(th) + v * std::sin(th)) * worldLength);
                ok = s.has_value();
                if (s) {
                    h.line << *s;
                }
            }
            if (!ok) {
                continue;
            }
            h.closed = true;
            // Direction of a drag across an edge-on ring: its longest screen extent.
            const auto su = screenOf(placement, p + u * worldLength);
            const auto sv = screenOf(placement, p + v * worldLength);
            const QPointF du = su ? *su - g.origin : QPointF();
            const QPointF dv = sv ? *sv - g.origin : QPointF();
            const QPointF d = length(du) >= length(dv) ? du : dv;
            h.direction = length(d) > 0 ? d / length(d) : QPointF(1, 0);
            h.pixelsPerUnit = perUnit;
            g.handles.push_back(h);
            continue;
        }
        const auto end = screenOf(placement, p + a * worldLength);
        if (!end) {
            continue;
        }
        const QPointF d = *end - g.origin;
        if (length(d) < size * 0.12) {
            continue; // pointing at the camera: no usable arrow
        }
        h.line << g.origin << *end;
        h.direction = d / length(d);
        h.pixelsPerUnit = length(d) / worldLength;
        g.handles.push_back(h);
    }
    return g;
}

std::optional<GizmoAxis> hitGizmo(const GizmoGeometry& g, const QPointF& canvasPos, double tolerance)
{
    std::optional<GizmoAxis> best;
    double bestDistance = tolerance;
    for (const GizmoHandle& h : g.handles) {
        const int n = static_cast<int>(h.line.size());
        const int segments = h.closed ? n : n - 1;
        for (int k = 0; k < segments; ++k) {
            const double d = distanceToSegment(canvasPos, h.line[k], h.line[(k + 1) % n]);
            if (d <= bestDistance) {
                bestDistance = d;
                best = h.axis;
            }
        }
    }
    return best;
}

model::Transform dragGizmo(const GizmoGeometry& g, GizmoAxis axis, const model::Transform& start, const QPointF& press,
                           const QPointF& now, double canvasScale, bool uniform)
{
    const auto it = std::find_if(g.handles.begin(), g.handles.end(), [axis](const GizmoHandle& h) {
        return h.axis == axis;
    });
    model::Transform t = start;
    if (it == g.handles.end()) {
        return t;
    }
    const GizmoHandle& h = *it;
    const QPointF delta = now - press;
    switch (g.mode) {
    case GizmoMode::Move: {
        // Mouse movement along the arrow, in world units, then project pixels.
        const double world = dot(delta, h.direction) / std::max(1e-9, h.pixelsPerUnit);
        double& v = valueOf(t, g.mode, axis);
        v = std::clamp(std::round((v + world / std::max(1e-9, canvasScale)) * 10.0) / 10.0, -1e6, 1e6);
        break;
    }
    case GizmoMode::Scale: {
        // Dragging the end of the bar by its own length doubles the scale.
        const double screenLength = h.line.size() == 2 ? length(h.line[1] - h.line[0]) : kGizmoSize;
        const double factor = std::max(0.01, 1.0 + dot(delta, h.direction) / std::max(1e-9, screenLength));
        auto scaled = [factor](double s) { return std::clamp(std::round(s * factor * 1000.0) / 1000.0, 0.001, 100.0); };
        if (uniform) {
            t.scaleX = scaled(start.scaleX);
            t.scaleY = scaled(start.scaleY);
            t.scaleZ = scaled(start.scaleZ);
        } else {
            double& v = valueOf(t, g.mode, axis);
            v = scaled(v);
        }
        break;
    }
    case GizmoMode::Rotate: {
        double degrees = 0.0;
        if (std::abs(h.axisDepth) >= 0.25) {
            // Turning around the screen position: clockwise on screen is a
            // positive turn around an axis that points away from the viewer.
            const QPointF a = press - g.origin;
            const QPointF b = now - g.origin;
            degrees = (std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x())) * 180.0 / kPi;
            degrees = std::remainder(degrees, 360.0);
            degrees *= h.axisDepth > 0 ? 1.0 : -1.0;
        } else {
            // Ring seen edge-on: along the ring, half a degree per pixel.
            degrees = dot(delta, h.direction) * 0.5;
        }
        double& v = valueOf(t, g.mode, axis);
        v += degrees; // v holds the value at the press
        v = uniform ? std::round(v / 15.0) * 15.0 : std::round(v * 10.0) / 10.0;
        v = std::clamp(v, -1e6, 1e6);
        break;
    }
    }
    return t;
}

} // namespace destiny::ui
