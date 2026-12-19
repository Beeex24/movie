#include "MotionPath.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace destiny::ui {

using namespace destiny::model;

namespace {

constexpr const char* kPositionPaths[3] = {param::kX, param::kY, param::kZ};

bool moves(const Clip& clip, int axis)
{
    const Animation* a = animationOf(clip, kPositionPaths[axis]);
    return a && !a->empty();
}

std::array<double, 3> position(const Transform& t)
{
    return {t.x, t.y, t.z};
}

} // namespace

std::array<double, 3> keyedPosition(const Clip& clip, std::int64_t frame)
{
    std::array<double, 3> p{clip.transform.x, clip.transform.y, clip.transform.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (const Animation* a = animationOf(clip, kPositionPaths[axis]); a && !a->empty()) {
            p[static_cast<std::size_t>(axis)] = a->linearValueAt(static_cast<double>(frame));
        }
    }
    return p;
}

std::optional<QPointF> motionPathPoint(const LayerBox& box, const Transform& now, const std::array<double, 3>& p,
                                       double canvasScale)
{
    const std::array<double, 3> d{p[0] - now.x, p[1] - now.y, p[2] - now.z};
    if (box.projected && box.placement) {
        const render::Placement3D& pl = *box.placement;
        const render::Vec3 world{pl.position.x + d[0] * canvasScale, pl.position.y + d[1] * canvasScale,
                                 pl.position.z + d[2] * canvasScale};
        const auto s = render::projectPoint(pl.projection, pl.view.transformPoint(world));
        if (!s) {
            return std::nullopt;
        }
        return QPointF((*s)[0], (*s)[1]);
    }
    // Standard drawing: Z has no effect on the canvas.
    return QPointF(box.anchorX + d[0] * canvasScale, box.anchorY + d[1] * canvasScale);
}

std::optional<MotionPath> buildMotionPath(const Clip& clip, const LayerBox& box, double localFrame,
                                          double canvasScale)
{
    const bool any = moves(clip, 0) || moves(clip, 1) || (box.projected && moves(clip, 2));
    if (!any || clip.duration < 1) {
        return std::nullopt;
    }
    const Transform now = transformAt(clip, localFrame);
    MotionPath path;
    const std::int64_t last = clip.duration - 1;
    const std::int64_t step = std::max<std::int64_t>(1, (last + kMaxMotionPathSamples - 1) / kMaxMotionPathSamples);
    QPolygonF line;
    for (std::int64_t f = 0;; f = std::min(last, f + step)) {
        const auto pt = motionPathPoint(box, now, position(transformAt(clip, static_cast<double>(f))), canvasScale);
        if (pt) {
            line << *pt;
            path.dots.push_back(*pt);
        } else if (!line.isEmpty()) {
            path.lines.push_back(std::move(line));
            line = {};
        }
        if (f == last) {
            break;
        }
    }
    if (line.size() > 0) {
        path.lines.push_back(std::move(line));
    }
    if (step > 1) {
        path.dots.clear(); // too dense to read
    }
    std::set<std::int64_t> frames;
    for (int axis = 0; axis < 3; ++axis) {
        if (const Animation* a = animationOf(clip, kPositionPaths[axis])) {
            for (const Keyframe& k : a->keys) {
                if (k.frame >= 0 && k.frame <= last) {
                    frames.insert(k.frame);
                }
            }
        }
    }
    for (const std::int64_t f : frames) {
        if (const auto pt = motionPathPoint(box, now, keyedPosition(clip, f), canvasScale)) {
            path.keys.push_back({f, *pt});
        }
    }
    return path;
}

std::optional<Transform> dragMotionPathKey(const Clip& clip, const LayerBox& box, const Transform& now,
                                           const Transform& start, const QPointF& canvasDelta, double canvasScale)
{
    // Screen pixels per project pixel along the screen's right and down at
    // the point's depth: move by the drag in those directions.
    const std::array<double, 3> right = box.projected ? box.screenRight : std::array<double, 3>{1, 0, 0};
    const std::array<double, 3> down = box.projected ? box.screenDown : std::array<double, 3>{0, 1, 0};
    const auto p0 = motionPathPoint(box, now, position(start), canvasScale);
    auto shifted = [&](const std::array<double, 3>& dir) {
        const std::array<double, 3> p{start.x + dir[0], start.y + dir[1], start.z + dir[2]};
        return motionPathPoint(box, now, p, canvasScale);
    };
    const auto pr = shifted(right);
    const auto pd = shifted(down);
    if (!p0 || !pr || !pd) {
        return std::nullopt;
    }
    // Solve canvasDelta = a * (pr - p0) + b * (pd - p0) for a, b (project pixels).
    const QPointF u = *pr - *p0;
    const QPointF v = *pd - *p0;
    const double det = u.x() * v.y() - u.y() * v.x();
    if (std::abs(det) < 1e-12) {
        return std::nullopt;
    }
    const double a = (canvasDelta.x() * v.y() - canvasDelta.y() * v.x()) / det;
    const double b = (u.x() * canvasDelta.y() - u.y() * canvasDelta.x()) / det;
    Transform t = start;
    const double d[3] = {a * right[0] + b * down[0], a * right[1] + b * down[1], a * right[2] + b * down[2]};
    double* out[3] = {&t.x, &t.y, &t.z};
    const double* from[3] = {&start.x, &start.y, &start.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (moves(clip, axis) && std::abs(d[axis]) > 1e-9) {
            *out[axis] = std::round(*from[axis] + d[axis]);
        }
    }
    return t;
}

} // namespace destiny::ui
