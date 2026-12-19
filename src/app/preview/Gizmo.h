#pragma once

// 3D gizmo of an extended (3D) object on the preview: geometry, hit-testing
// and turning a drag into placement values. Pure computation (no widgets),
// so it is tested directly; PreviewInteraction drives it.
//
// Handles (docs/CAMERA.md "3D Gizmo"):
//   Move    arrows along the world axes X (red), Y (green), Z (blue)
//   Rotate  rings for the object's X / Y / Z rotation values (the rings are
//           around the axes those values turn about: Rz*Ry*ex, Rz*ey, ez)
//   Scale   bars along the object's own axes; X/Y/Z scale
// All sizes are in canvas pixels on screen (constant whatever the depth).

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#include "destiny/render/Space3D.h"
#endif

#include <QColor>
#include <QPointF>
#include <QPolygonF>

#include <array>
#include <optional>
#include <vector>

namespace destiny::ui {

enum class GizmoMode { Move, Rotate, Scale };
enum class GizmoAxis { X, Y, Z };

struct GizmoHandle {
    GizmoAxis axis = GizmoAxis::X;
    QPolygonF line;      ///< canvas pixels: arrow / bar from the origin, or a closed ring
    bool closed = false; ///< ring
    QColor color;
    /// Move / scale: screen direction (unit) and length in canvas pixels of
    /// one world unit (canvas pixel) along the axis; rotate: the axis'
    /// depth direction (eye-space z of the unit axis; > 0 points away).
    QPointF direction;
    double pixelsPerUnit = 0.0;
    double axisDepth = 0.0;
};

struct GizmoGeometry {
    GizmoMode mode = GizmoMode::Move;
    QPointF origin; ///< the object's position on screen
    std::vector<GizmoHandle> handles;
};

/// Screen length of an arrow / ring radius (canvas pixels at 1:1 preview).
inline constexpr double kGizmoSize = 70.0;

/// The gizmo of an object at `placement` (its position and camera) with
/// placement values `t`. `size`: arrow length on screen in canvas pixels.
/// nullopt when the object's position is not in front of the camera.
/// Axes that point (nearly) at the camera have no arrow / bar.
[[nodiscard]] std::optional<GizmoGeometry> buildGizmo(GizmoMode mode, const render::Placement3D& placement,
                                                      const model::Transform& t, double size = kGizmoSize);

/// The handle under `canvasPos` (closest within `tolerance` canvas pixels).
[[nodiscard]] std::optional<GizmoAxis> hitGizmo(const GizmoGeometry& g, const QPointF& canvasPos, double tolerance);

/// New placement after dragging `axis` from `press` to `now` (canvas
/// pixels), from the values `start` at the press, with the geometry at the
/// press. `canvasScale`: canvas pixels per project pixel. `uniform`
/// (Shift): scaling changes X, Y and Z together; rotation snaps to 15°.
[[nodiscard]] model::Transform dragGizmo(const GizmoGeometry& g, GizmoAxis axis, const model::Transform& start,
                                         const QPointF& press, const QPointF& now, double canvasScale,
                                         bool uniform);

} // namespace destiny::ui
