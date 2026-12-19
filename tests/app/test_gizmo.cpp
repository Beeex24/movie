// Camera phase 5: the 3D gizmo and camera navigation (pure computation).

#include "preview/CameraNavigation.h"
#include "preview/Gizmo.h"

#include "destiny/render/Space3D.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::ui;
using Catch::Approx;

namespace {

render::Placement3D placementOf(const model::Transform& t, double cs = 1.0, int w = 1920, int h = 1080)
{
    return render::defaultPlacement(t, cs, w, h);
}

const GizmoHandle* handle(const GizmoGeometry& g, GizmoAxis a)
{
    for (const auto& h : g.handles) {
        if (h.axis == a) {
            return &h;
        }
    }
    return nullptr;
}

/// Screen position of a world point (canvas pixels) under the camera.
std::array<double, 2> screen(const model::CameraSettings& c, const render::Vec3& p)
{
    const auto v = render::cameraViewFor(c, 1.0, 1920, 1080);
    return *render::projectPoint(v.projection, v.view.transformPoint(p));
}

} // namespace

TEST_CASE("gizmo geometry: arrows on screen, axes facing the camera dropped", "[camera][gizmo]")
{
    model::Transform t;
    t.x = 100;
    t.y = -50;
    const auto g = buildGizmo(GizmoMode::Move, placementOf(t), t, 70);
    REQUIRE(g);
    CHECK(g->origin == QPointF(1060, 490));
    // X to the right, Y down, both 70 px; Z points straight at the camera: no arrow.
    REQUIRE(handle(*g, GizmoAxis::X));
    REQUIRE(handle(*g, GizmoAxis::Y));
    CHECK_FALSE(handle(*g, GizmoAxis::Z));
    CHECK(handle(*g, GizmoAxis::X)->line[1].x() == Approx(1130));
    CHECK(handle(*g, GizmoAxis::Y)->line[1].y() == Approx(560));
    CHECK(handle(*g, GizmoAxis::X)->pixelsPerUnit == Approx(1.0));

    // Far away (depth scale 0.5): still 70 px on screen, 0.5 px per unit.
    t.z = 1024;
    const auto far = buildGizmo(GizmoMode::Move, placementOf(t), t, 70);
    REQUIRE(far);
    CHECK(handle(*far, GizmoAxis::X)->line[1].x() - far->origin.x() == Approx(70));
    CHECK(handle(*far, GizmoAxis::X)->pixelsPerUnit == Approx(0.5));

    // Seen from the side the Z arrow appears.
    render::Placement3D side = placementOf(model::Transform{});
    side.view = *render::lookAtMatrix({-1000, -400, -800}, {0, 0, 0});
    const auto angled = buildGizmo(GizmoMode::Move, side, model::Transform{}, 70);
    REQUIRE(angled);
    CHECK(handle(*angled, GizmoAxis::Z));

    // Behind the camera: no gizmo.
    t = model::Transform{};
    t.z = -2000;
    CHECK_FALSE(buildGizmo(GizmoMode::Move, placementOf(t), t, 70));

    // Hit-testing: on the X arrow, not elsewhere.
    t = model::Transform{};
    const auto at = buildGizmo(GizmoMode::Move, placementOf(t), t, 70);
    CHECK(hitGizmo(*at, QPointF(960 + 35, 541), 6) == GizmoAxis::X);
    CHECK(hitGizmo(*at, QPointF(959, 540 + 50), 6) == GizmoAxis::Y);
    CHECK_FALSE(hitGizmo(*at, QPointF(960 + 35, 560), 6));
}

TEST_CASE("gizmo drags: move by the screen distance at the object's depth", "[camera][gizmo]")
{
    model::Transform t;
    const auto g = *buildGizmo(GizmoMode::Move, placementOf(t, 0.5, 960, 540), t, 35);
    // Preview at half size: 20 canvas px along X = 40 project px. Movement across the arrow is ignored.
    model::Transform moved = dragGizmo(g, GizmoAxis::X, t, QPointF(500, 270), QPointF(520, 290), 0.5, false);
    CHECK(moved.x == Approx(40));
    CHECK(moved.y == 0.0);
    moved = dragGizmo(g, GizmoAxis::Y, t, QPointF(480, 300), QPointF(480, 290), 0.5, false);
    CHECK(moved.y == Approx(-20));

    // Twice as far: twice the movement per pixel.
    t.z = 1024;
    const auto far = *buildGizmo(GizmoMode::Move, placementOf(t, 0.5, 960, 540), t, 35);
    moved = dragGizmo(far, GizmoAxis::X, t, QPointF(490, 270), QPointF(510, 270), 0.5, false);
    CHECK(moved.x == Approx(80));
    CHECK(moved.z == 1024.0);

    // Z from the side: dragging along the Z arrow changes Z.
    render::Placement3D side = placementOf(model::Transform{});
    side.view = *render::lookAtMatrix({-1000, -400, -800}, {0, 0, 0});
    const auto sg = *buildGizmo(GizmoMode::Move, side, model::Transform{}, 70);
    const GizmoHandle* z = handle(sg, GizmoAxis::Z);
    REQUIRE(z);
    const QPointF along = z->direction * 30.0;
    moved = dragGizmo(sg, GizmoAxis::Z, model::Transform{}, sg.origin, sg.origin + along, 1.0, false);
    CHECK(moved.z == Approx(30.0 / z->pixelsPerUnit).margin(0.06));
    CHECK(moved.x == 0.0);
}

TEST_CASE("gizmo drags: scale and rotate", "[camera][gizmo]")
{
    model::Transform t;
    t.scaleX = 0.5;
    t.scaleY = 0.5;
    const auto s = *buildGizmo(GizmoMode::Scale, placementOf(t), t, 70);
    // Dragging the X bar's end out by its own length doubles X only.
    model::Transform scaled = dragGizmo(s, GizmoAxis::X, t, QPointF(1030, 540), QPointF(1100, 540), 1.0, false);
    CHECK(scaled.scaleX == Approx(1.0));
    CHECK(scaled.scaleY == 0.5);
    // Shift: all three together.
    scaled = dragGizmo(s, GizmoAxis::X, t, QPointF(1030, 540), QPointF(1100, 540), 1.0, true);
    CHECK(scaled.scaleY == Approx(1.0));
    CHECK(scaled.scaleZ == Approx(2.0));
    // Dragging inwards past the centre never reaches zero.
    scaled = dragGizmo(s, GizmoAxis::X, t, QPointF(1030, 540), QPointF(800, 540), 1.0, false);
    CHECK(scaled.scaleX > 0.0);

    // Scale bars follow the object's own axes: Z rotation 90° turns the X bar downwards.
    model::Transform turned;
    turned.rotation = 90;
    const auto ts = *buildGizmo(GizmoMode::Scale, placementOf(turned), turned, 70);
    CHECK(handle(ts, GizmoAxis::X)->line[1].y() == Approx(610));

    // Rotation: the Z ring faces the viewer; a quarter turn clockwise on screen is +90°.
    const auto r = *buildGizmo(GizmoMode::Rotate, placementOf(model::Transform{}), model::Transform{}, 70);
    REQUIRE(handle(r, GizmoAxis::Z));
    CHECK(handle(r, GizmoAxis::Z)->closed);
    model::Transform rot =
        dragGizmo(r, GizmoAxis::Z, model::Transform{}, QPointF(1030, 540), QPointF(960, 610), 1.0, false);
    CHECK(rot.rotation == Approx(90));
    rot = dragGizmo(r, GizmoAxis::Z, model::Transform{}, QPointF(1030, 540), QPointF(1020, 560), 1.0, true);
    CHECK(std::fmod(rot.rotation, 15.0) == 0.0); // Shift: 15° steps
    // The X ring is seen edge-on: dragging along it turns by half a degree per pixel.
    const GizmoHandle* x = handle(r, GizmoAxis::X);
    REQUIRE(x);
    rot = dragGizmo(r, GizmoAxis::X, model::Transform{}, r.origin, r.origin + x->direction * 40.0, 1.0, false);
    CHECK(std::abs(rot.rotationX) == Approx(20));
}

TEST_CASE("camera navigation: turn, orbit, pan, zoom, dolly, reset", "[camera][camera-nav]")
{
    model::CameraSettings c;
    // Look around: right / up.
    model::CameraSettings t = turnCamera(c, 40, -40);
    CHECK(t.rotationY == Approx(10));
    CHECK(t.rotationX == Approx(10));
    CHECK(t.z == c.z);

    // Orbit: around the target at the same distance, the target stays in the centre.
    c.useTarget = true;
    c.targetZ = 200;
    const double distance = std::hypot(0.0, 0.0, 200.0 - c.z);
    t = turnCamera(c, 120, 60);
    CHECK(std::hypot(t.x - t.targetX, t.y - t.targetY, t.z - t.targetZ) == Approx(distance));
    CHECK(t.x != Approx(c.x));
    const auto centre = screen(t, {0, 0, 200});
    CHECK(centre[0] == Approx(960));
    CHECK(centre[1] == Approx(540));
    // Elevation stops short of straight above.
    t = turnCamera(c, 0, 4000);
    CHECK(std::abs(t.y - t.targetY) < distance);
    CHECK(std::hypot(t.x - t.targetX, t.z - t.targetZ) > 1.0);

    // Pan: the scene follows the mouse (at the screen plane for the default camera).
    model::CameraSettings plain;
    const auto before = screen(plain, {0, 0, 0});
    const model::CameraSettings panned = panCamera(plain, 30, -12, 1.0);
    const auto after = screen(panned, {0, 0, 0});
    CHECK(after[0] - before[0] == Approx(30));
    CHECK(after[1] - before[1] == Approx(-12));
    // At a 1/2 preview a canvas pixel is two project pixels.
    CHECK(panCamera(plain, 10, 0, 0.5).x == Approx(-20));
    // With a target, the target moves along.
    const model::CameraSettings tp = panCamera(c, 10, 0, 1.0);
    CHECK(tp.targetX - c.targetX == Approx(tp.x - c.x));

    // Zoom: x1.1 per step, within range.
    CHECK(zoomCamera(plain, 1).zoom == Approx(1.1));
    CHECK(zoomCamera(plain, -1).zoom == Approx(1.0 / 1.1).epsilon(1e-3));
    CHECK(zoomCamera(plain, 1000).zoom == 100.0);
    CHECK(zoomCamera(plain, -1000).zoom == Approx(0.01));

    // Dolly: forward by a tenth of the distance; never past the target.
    CHECK(dollyCamera(plain, 1).z == Approx(-1024 + 102.4));
    model::CameraSettings close = c;
    close.z = 150; // 50 in front of the target
    CHECK(dollyCamera(close, 100).z <= 190.0 + 1e-9);

    // Reset keeps the target layers.
    model::CameraSettings odd = c;
    odd.targetLayers = 3;
    odd.zoom = 2;
    const model::CameraSettings reset = resetCamera(odd);
    CHECK(reset.targetLayers == 3);
    model::CameraSettings expected;
    expected.targetLayers = 3;
    CHECK(reset == expected);
}
