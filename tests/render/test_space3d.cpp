// Camera phase 1: 3D math, perspective and the plane compositor, and that
// standard drawing is untouched.

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Space3D.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;
using Catch::Approx;

namespace {

bool near(const Vec3& a, const Vec3& b, double eps = 1e-9)
{
    return std::abs(a.x - b.x) < eps && std::abs(a.y - b.y) < eps && std::abs(a.z - b.z) < eps;
}

RgbaImage solid(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    return RgbaImage(w, h, r, g, b, 255);
}

/// Bounding box of pixels that differ from black: {minX, minY, maxX, maxY}, or all -1.
std::array<int, 4> drawnBox(const RgbaImage& img)
{
    std::array<int, 4> box{-1, -1, -1, -1};
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            const std::uint8_t* p = img.pixel(x, y);
            if (p[0] > 128 || p[1] > 128 || p[2] > 128) {
                if (box[0] < 0) {
                    box = {x, y, x, y};
                }
                box[0] = std::min(box[0], x);
                box[1] = std::min(box[1], y);
                box[2] = std::max(box[2], x);
                box[3] = std::max(box[3], y);
            }
        }
    }
    return box;
}

int maxDifference(const RgbaImage& a, const RgbaImage& b)
{
    int d = 0;
    for (std::size_t i = 0; i < a.pixels.size(); ++i) {
        d = std::max(d, std::abs(int(a.pixels[i]) - int(b.pixels[i])));
    }
    return d;
}

} // namespace

TEST_CASE("matrices: rotations, order and composition", "[camera][space3d]")
{
    // Z: clockwise on screen with Y down (same as standard drawing).
    CHECK(near(Mat4::rotationZ(90).transformPoint({1, 0, 0}), {0, 1, 0}));
    // X: the top (Y < 0) comes towards the viewer (Z < 0).
    CHECK(near(Mat4::rotationX(90).transformPoint({0, -1, 0}), {0, 0, -1}));
    // Y: the right side comes towards the viewer.
    CHECK(near(Mat4::rotationY(90).transformPoint({1, 0, 0}), {0, 0, -1}));
    // Exact quarter turns, no rounding noise; full turns are the identity.
    CHECK(Mat4::rotationZ(360) == Mat4::identity());
    CHECK(Mat4::rotationX(-270) == Mat4::rotationX(90));

    // Order: X first, then Y, then Z.
    Transform t;
    t.rotationX = 90;
    t.rotationY = 90;
    // (0,-1,0) -X-> (0,0,-1) -Y-> (-1,0,0)
    CHECK(near(objectRotation(t).transformPoint({0, -1, 0}), {-1, 0, 0}));
    t.rotation = 90; // -Z-> (0,-1,0)
    CHECK(near(objectRotation(t).transformPoint({0, -1, 0}), {0, -1, 0}));

    const Mat4 a = Mat4::translation(1, 2, 3) * Mat4::scaling(2, 3, 4);
    CHECK(near(a.transformPoint({1, 1, 1}), {3, 5, 7}));
    CHECK(near(a.transformVector({1, 1, 1}), {2, 3, 4}));
}

TEST_CASE("model matrix: position, anchor and scale", "[camera][space3d]")
{
    Transform t;
    t.x = 100;
    t.y = -50;
    t.z = 200;
    t.scaleX = 2;
    t.scaleY = 3;
    t.scaleZ = 4;
    t.anchorX = 10;
    t.anchorY = 20;
    t.anchorZ = 5;
    t.rotationY = 37;
    t.rotationX = -12;
    t.rotation = 80;
    const double cs = 0.5;
    const Mat4 m = planeModelMatrix(t, cs);
    // The anchor (in the scaled picture: anchor x scale x canvas scale) lands at the position.
    const Vec3 anchorLocal{t.anchorX * t.scaleX * cs, t.anchorY * t.scaleY * cs, t.anchorZ * t.scaleZ * cs};
    CHECK(near(m.transformPoint(anchorLocal), {t.x * cs, t.y * cs, t.z * cs}, 1e-9));
    // Rotation is around the anchor: distances from it are kept.
    const Vec3 p = m.transformPoint({0, 0, 0});
    const double d = std::hypot(p.x - t.x * cs, p.y - t.y * cs, p.z - t.z * cs);
    CHECK(d == Approx(std::hypot(anchorLocal.x, anchorLocal.y, anchorLocal.z)));

    // No anchor, no rotation: a pure translation.
    Transform plain;
    plain.x = 7;
    plain.y = 8;
    plain.z = 9;
    plain.scaleX = 5; // the picture is already drawn at its scaled size
    CHECK(planeModelMatrix(plain, 1.0) == Mat4::translation(7, 8, 9));
}

TEST_CASE("perspective projection", "[camera][space3d]")
{
    const Perspective view{1024, 960, 540};
    // Eye space: the default camera is 1024 in front of the screen plane.
    // On the screen plane: exactly where standard drawing puts it.
    CHECK((*projectPoint(view, {100, -50, 1024}))[0] == 1060.0);
    CHECK((*projectPoint(view, {100, -50, 1024}))[1] == 490.0);
    // Twice as far away: half the distance from the centre.
    CHECK((*projectPoint(view, {100, -50, 2048}))[0] == 1010.0);
    CHECK((*projectPoint(view, {100, -50, 2048}))[1] == 515.0);
    // Closer: larger.
    CHECK((*projectPoint(view, {100, 0, 512}))[0] == 1160.0);
    // At or behind the eye: not projected.
    CHECK_FALSE(projectPoint(view, {0, 0, 0}));
    CHECK_FALSE(projectPoint(view, {0, 0, -5000}));

    Transform t;
    t.z = 1024;
    const Placement3D pl = defaultPlacement(t, 0.25, 480, 270);
    CHECK(pl.projection.focal == 256.0);
    CHECK(depthScale(pl) == Approx(0.5));
    const auto quad = projectedQuad(pl, 100, 50);
    REQUIRE(quad);
    CHECK((*quad)[0] == Approx(240 - 25)); // top-left x
    CHECK((*quad)[1] == Approx(135 - 12.5));
    CHECK((*quad)[4] == Approx(240 + 25)); // bottom-right
    CHECK((*quad)[5] == Approx(135 + 12.5));
    t.z = -2000;
    CHECK(depthScale(defaultPlacement(t, 0.25, 480, 270)) == 0.0);
    CHECK_FALSE(projectedQuad(defaultPlacement(t, 0.25, 480, 270), 100, 50));
}

TEST_CASE("plane compositor matches standard drawing on the screen plane", "[camera][space3d]")
{
    RgbaImage picture(64, 40, 0, 0, 0, 0);
    for (int y = 0; y < picture.height; ++y) {
        for (int x = 0; x < picture.width; ++x) {
            std::uint8_t* p = picture.pixel(x, y);
            p[0] = static_cast<std::uint8_t>(x * 4);
            p[1] = static_cast<std::uint8_t>(y * 6);
            p[2] = 200;
            p[3] = static_cast<std::uint8_t>(x < 8 ? 128 : 255);
        }
    }
    Transform t;
    t.x = 13;
    t.y = -7;
    const double cs = 1.0;
    RgbaImage flat(200, 120, 10, 20, 30, 255);
    RgbaImage spatial = flat;
    compositeTransformed(flat, picture, 100 + t.x, 60 + t.y, 0.0, 0.8);
    compositeProjected(spatial, picture, defaultPlacement(t, cs, 200, 120), 0, 0, 0.8);
    CHECK(maxDifference(flat, spatial) <= 1);

    // Z rotation alone equals the 2D rotation.
    t.rotation = 33;
    RgbaImage flatRot(200, 120, 10, 20, 30, 255);
    RgbaImage spatialRot = flatRot;
    compositeTransformed(flatRot, picture, 100 + t.x, 60 + t.y, 33.0, 1.0);
    compositeProjected(spatialRot, picture, defaultPlacement(t, cs, 200, 120), 0, 0, 1.0);
    CHECK(maxDifference(flatRot, spatialRot) <= 2);
}

TEST_CASE("depth, rotation and clipping of planes", "[camera][space3d]")
{
    const RgbaImage picture = solid(200, 100, 255, 255, 255);
    auto draw = [&](const Transform& t) {
        RgbaImage canvas(480, 270, 0, 0, 0, 255);
        compositeProjected(canvas, picture, defaultPlacement(t, 1.0, 480, 270), 0, 0, 1.0);
        return canvas;
    };
    Transform t;
    // Screen plane: 200x100 centred.
    auto box = drawnBox(draw(t));
    CHECK(box[2] - box[0] + 1 == 200);
    CHECK(box[3] - box[1] + 1 == 100);
    // Z = focal: half size.
    t.z = 1024;
    box = drawnBox(draw(t));
    CHECK(std::abs(box[2] - box[0] + 1 - 100) <= 1);
    CHECK(std::abs(box[3] - box[1] + 1 - 50) <= 1);
    // Closer: larger.
    t.z = -512;
    box = drawnBox(draw(t));
    CHECK(std::abs(box[2] - box[0] + 1 - 400) <= 1);

    // Y rotation 60°: the right side comes closer (taller), the left goes away.
    t = Transform{};
    t.rotationY = 60;
    const RgbaImage turned = draw(t);
    box = drawnBox(turned);
    const auto quad = projectedQuad(defaultPlacement(t, 1.0, 480, 270), 200, 100);
    REQUIRE(quad);
    CHECK(std::abs(box[0] - static_cast<int>(std::floor((*quad)[0]))) <= 1);
    CHECK(std::abs(box[2] - static_cast<int>(std::floor((*quad)[2]))) <= 1);
    auto columnHeight = [&](const RgbaImage& img, int x) {
        int n = 0;
        for (int y = 0; y < img.height; ++y) {
            n += img.pixel(x, y)[0] > 128 ? 1 : 0;
        }
        return n;
    };
    CHECK(columnHeight(turned, box[2] - 2) > columnHeight(turned, box[0] + 2));

    // Edge-on (90° around X): nothing.
    t = Transform{};
    t.rotationX = 90;
    CHECK(drawnBox(draw(t))[0] == -1);
    // Behind the viewer: nothing.
    t = Transform{};
    t.z = -3000;
    CHECK(drawnBox(draw(t))[0] == -1);
    // Crossing the eye (a floor reaching behind the viewer): drawn and clipped, no crash.
    const RgbaImage floor = solid(4000, 4000, 255, 255, 255);
    t = Transform{};
    t.rotationX = 90;
    t.y = 100;
    RgbaImage canvas(480, 270, 0, 0, 0, 255);
    compositeProjected(canvas, floor, defaultPlacement(t, 1.0, 480, 270), 0, 0, 1.0);
    box = drawnBox(canvas);
    CHECK(box[1] > 135);          // only below the horizon
    CHECK(box[3] == 269);         // down to the bottom edge
    CHECK(box[2] - box[0] > 400); // and wide
    // Back side is visible too (180° around Y = mirrored).
    t = Transform{};
    t.rotationY = 180;
    CHECK(drawnBox(draw(t))[0] != -1);
}

TEST_CASE("frame plan: standard drawing unchanged, extended layers placed in 3D", "[camera][space3d]")
{
    Project p;
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = "3D";
    c.duration = 30;
    c.transform.x = 100;
    c.transform.rotation = 25;
    c.transform.z = 500;       // ignored by standard drawing
    c.transform.rotationX = 40;
    p.mainScene().timeline.tracks[0].clips.push_back(c);

    const FramePlan standard = buildFramePlan(p, 0, 960, 540);
    REQUIRE(standard.layers.size() == 1);
    CHECK_FALSE(standard.layers[0].space);
    CHECK(standard.layers[0].rotation == 25.0);
    CHECK(standard.layers[0].centerX == 480 + 50);

    // The same plan as a clip without any 3D values (standard drawing ignores them).
    Project q;
    Clip plain = c;
    plain.transform.z = 0;
    plain.transform.rotationX = 0;
    q.mainScene().timeline.tracks[0].clips.push_back(plain);
    CHECK(buildFramePlan(q, 0, 960, 540).layers == standard.layers);

    REQUIRE(edit::setRenderMode(p.mainScene().timeline, c.id, RenderMode::Extended));
    const FramePlan ext = buildFramePlan(p, 0, 960, 540);
    REQUIRE(ext.layers.size() == 1);
    REQUIRE(ext.layers[0].space);
    CHECK(ext.layers[0].rotation == 0.0); // the rotation lives in the placement
    CHECK(ext.layers[0].space->projection.focal == 512.0);
    CHECK(ext.layers[0].space->view == defaultViewMatrix(0.5));
    CHECK(ext.layers[0].space->position.z == 250.0);
    CHECK(ext.layers[0].space->model == planeModelMatrix(c.transform, 0.5));
}

TEST_CASE("view matrices: camera pose, look-at and inverse", "[camera][space3d][phase2]")
{
    // The default camera is a camera at (0, 0, -1024) that is not turned.
    CHECK(viewMatrix({0, 0, -1024}, 0, 0, 0) == defaultViewMatrix(1.0));
    CHECK(*lookAtMatrix({0, 0, -1024}, {0, 0, 0}) == defaultViewMatrix(1.0));
    CHECK_FALSE(lookAtMatrix({1, 2, 3}, {1, 2, 3}));

    // A rigid matrix times its inverse is the identity.
    const Mat4 pose = Mat4::translation(10, -20, 30) * rotationXYZ(12, -34, 56);
    const Mat4 back = pose * pose.rigidInverse();
    for (int i = 0; i < 16; ++i) {
        CHECK(std::abs(back.m[static_cast<std::size_t>(i)] - Mat4::identity().m[static_cast<std::size_t>(i)]) < 1e-12);
    }

    const Perspective proj{1024, 960, 540};
    // Looking at a target from anywhere puts the target in the centre of the screen.
    for (const Vec3 eye : {Vec3{1500, 0, 0}, Vec3{300, -800, -600}, Vec3{0, 0, 2000}, Vec3{0, -1500, 0}}) {
        const Vec3 target{100, 50, 200};
        const auto view = lookAtMatrix(eye, target, 0);
        REQUIRE(view);
        const auto p = projectPoint(proj, view->transformPoint(target));
        REQUIRE(p);
        CHECK((*p)[0] == Approx(960));
        CHECK((*p)[1] == Approx(540));
        // Distance is kept (no scale in a view matrix).
        CHECK(view->transformPoint(target).z == Approx(length(target - eye)));
    }
    // Screen-down stays world-down when looking from the side.
    const Mat4 side = *lookAtMatrix({-1000, 0, 0}, {0, 0, 0});
    CHECK(side.transformPoint({0, 100, 0}).y == Approx(100));
    // Roll turns the picture clockwise on screen.
    const Mat4 rolled = *lookAtMatrix({0, 0, -1024}, {0, 0, 0}, 90);
    const auto right = projectPoint(proj, rolled.transformPoint({100, 0, 0}));
    CHECK((*right)[0] == Approx(960).margin(1e-9));
    CHECK((*right)[1] < 540); // world right appears above the centre after a 90° clockwise roll of the camera

    // A camera turned 90° around Y (looking along +X) sees the point on its axis in the centre.
    const Mat4 turned = viewMatrix({0, 0, 0}, 0, 90, 0);
    const Vec3 eyeSpace = turned.transformPoint({500, 0, 0});
    CHECK(std::abs(eyeSpace.x) < 1e-9);
    CHECK(eyeSpace.z == Approx(500));
}

TEST_CASE("projection matrix and angle of view", "[camera][space3d][phase2]")
{
    const Perspective proj{800, 640, 360};
    const Mat4 p = projectionMatrix(proj, 1.0, 10000.0);
    for (const Vec3 e : {Vec3{100, -40, 300}, Vec3{-500, 200, 2000}, Vec3{0, 0, 1}}) {
        const Vec4 clip = p.transform({e.x, e.y, e.z, 1});
        const auto s = projectPoint(proj, e);
        REQUIRE(s);
        CHECK(clip.x / clip.w == Approx((*s)[0]));
        CHECK(clip.y / clip.w == Approx((*s)[1]));
        CHECK(clip.w == Approx(e.z));
    }
    CHECK(p.transform({0, 0, 1, 1}).z / p.transform({0, 0, 1, 1}).w == Approx(0).margin(1e-12));
    CHECK(p.transform({0, 0, 10000, 1}).z / 10000 == Approx(1));

    CHECK(focalForFieldOfView(90, 1920) == Approx(960));
    CHECK(fieldOfViewForFocal(960, 1920) == Approx(90));
    CHECK(fieldOfViewForFocal(focalForFieldOfView(37.5, 1280), 1280) == Approx(37.5));
    // The default focal length on a full HD canvas.
    CHECK(fieldOfViewForFocal(1024, 1920) == Approx(86.3).margin(0.1));
}

namespace {

std::array<int, 3> rgbAt(const RgbaImage& img, int x, int y)
{
    const std::uint8_t* p = img.pixel(x, y);
    return {p[0], p[1], p[2]};
}

} // namespace

TEST_CASE("depth: nearer planes hide farther ones, also where planes cross", "[camera][space3d][phase2]")
{
    const RgbaImage red = solid(300, 200, 255, 0, 0);
    const RgbaImage blue = solid(300, 200, 0, 0, 255);
    auto planeAt = [](const RgbaImage& pic, const Transform& t) {
        return ScenePlane{&pic, defaultPlacement(t, 1.0, 480, 270), 0, 0, 1.0};
    };

    // Red in front (z = -200), blue behind (z = 300) but later in layer order.
    Transform near;
    near.z = -200;
    Transform far;
    far.z = 300;
    RgbaImage canvas(480, 270, 0, 0, 0, 255);
    const auto order = compositeScene(canvas, {planeAt(red, near), planeAt(blue, far)});
    CHECK(order == std::vector<std::size_t>{1, 0}); // far first
    CHECK(rgbAt(canvas, 240, 135) == std::array<int, 3>{255, 0, 0});
    // Without the 3D group (layer order), blue would cover red.
    RgbaImage layered(480, 270, 0, 0, 0, 255);
    compositeProjected(layered, red, defaultPlacement(near, 1.0, 480, 270), 0, 0, 1.0);
    compositeProjected(layered, blue, defaultPlacement(far, 1.0, 480, 270), 0, 0, 1.0);
    CHECK(rgbAt(layered, 240, 135) == std::array<int, 3>{0, 0, 255});

    // Crossing planes (an X seen from above): left half red in front, right half blue.
    Transform a;
    a.rotationY = 40; // right side comes forward
    Transform b;
    b.rotationY = -40; // left side comes forward
    RgbaImage cross(480, 270, 0, 0, 0, 255);
    compositeScene(cross, {planeAt(red, a), planeAt(blue, b)});
    CHECK(rgbAt(cross, 240 + 60, 135) == std::array<int, 3>{255, 0, 0}); // right: red is nearer
    CHECK(rgbAt(cross, 240 - 60, 135) == std::array<int, 3>{0, 0, 255}); // left: blue is nearer
    // The same with the order swapped: depth decides, not the order.
    RgbaImage swapped(480, 270, 0, 0, 0, 255);
    compositeScene(swapped, {planeAt(blue, b), planeAt(red, a)});
    CHECK(rgbAt(swapped, 240 + 60, 135) == std::array<int, 3>{255, 0, 0});
    CHECK(rgbAt(swapped, 240 - 60, 135) == std::array<int, 3>{0, 0, 255});

    // A half-transparent plane in front shows what is behind it.
    RgbaImage glass(480, 270, 0, 0, 0, 255);
    ScenePlane front = planeAt(red, near);
    front.opacity = 0.5;
    compositeScene(glass, {planeAt(blue, far), front});
    const auto mixed = rgbAt(glass, 240, 135);
    CHECK(std::abs(mixed[0] - 128) <= 1);
    CHECK(std::abs(mixed[2] - 127) <= 1);

    // Coplanar planes: the later one wins (layer order), like standard drawing.
    RgbaImage same(480, 270, 0, 0, 0, 255);
    compositeScene(same, {planeAt(red, Transform{}), planeAt(blue, Transform{})});
    CHECK(rgbAt(same, 240, 135) == std::array<int, 3>{0, 0, 255});
}

TEST_CASE("a turned camera changes the picture", "[camera][space3d][phase2]")
{
    const RgbaImage white = solid(200, 200, 255, 255, 255);
    Placement3D pl = defaultPlacement(Transform{}, 1.0, 480, 270);
    RgbaImage straight(480, 270, 0, 0, 0, 255);
    compositeProjected(straight, white, pl, 0, 0, 1.0);
    // Camera moved right (+X) and looking at the origin: the plane is seen at an angle, still centred.
    pl.view = *lookAtMatrix({700, 0, -700}, {0, 0, 0});
    RgbaImage angled(480, 270, 0, 0, 0, 255);
    compositeProjected(angled, white, pl, 0, 0, 1.0);
    const auto s = drawnBox(straight);
    const auto a = drawnBox(angled);
    CHECK(a[2] - a[0] < s[2] - s[0]); // narrower
    CHECK(std::abs((a[0] + a[2]) / 2 - 240) < 25);
    CHECK(pl.view.transformPoint({0, 0, 0}).z == Approx(std::hypot(700.0, 700.0)));
}

namespace {

Clip textClip(const char* text, RenderMode mode, std::int64_t start = 0, std::int64_t duration = 30)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = text;
    c.start = start;
    c.duration = duration;
    c.renderMode = mode;
    return c;
}

Clip cameraClip(const CameraSettings& s, std::int64_t start = 0, std::int64_t duration = 30)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Camera;
    c.start = start;
    c.duration = duration;
    c.camera = s;
    return c;
}

/// Adds video tracks until there are `n`.
void videoTracks(Project& p, std::size_t n)
{
    auto& tracks = p.mainScene().timeline.tracks;
    std::size_t video = 0;
    for (const auto& t : tracks) {
        video += t.kind == TrackKind::Video ? 1 : 0;
    }
    while (video < n) {
        REQUIRE(edit::addTrack(p.mainScene().timeline, TrackKind::Video, video, "V"));
        ++video;
    }
}

} // namespace

TEST_CASE("camera view: defaults, position, rotation, zoom and target", "[camera][camera-object][phase3]")
{
    const CameraView d = defaultCameraView(0.5, 960, 540);
    CHECK(cameraViewFor(CameraSettings{}, 0.5, 960, 540) == d);

    CameraSettings s;
    s.zoom = 2.0;
    CHECK(cameraViewFor(s, 0.5, 960, 540).projection.focal == 1024.0);
    s.zoom = 1.0;
    s.focalLength = 2048;
    CHECK(cameraViewFor(s, 1.0, 1920, 1080).projection.focal == 2048.0);

    // Looking at a target: the target is in the centre of the screen.
    s = CameraSettings{};
    s.x = 800;
    s.y = -300;
    s.useTarget = true;
    s.targetX = 100;
    s.targetY = 50;
    s.targetZ = 200;
    const CameraView look = cameraViewFor(s, 1.0, 1920, 1080);
    const auto c = projectPoint(look.projection, look.view.transformPoint({100, 50, 200}));
    REQUIRE(c);
    CHECK((*c)[0] == Approx(960));
    CHECK((*c)[1] == Approx(540));
    // Target at the camera: the rotation is used instead.
    s.targetX = s.x;
    s.targetY = s.y;
    s.targetZ = s.z;
    s.rotationY = 30;
    CHECK(cameraViewFor(s, 1.0, 1920, 1080).view == viewMatrix({800, -300, -1024}, 0, 30, 0));
}

TEST_CASE("frame plan: the camera films the extended layers below it", "[camera][camera-object][phase3]")
{
    Project p;
    videoTracks(p, 4);
    auto& tl = p.mainScene().timeline;
    // Video tracks top to bottom: 0 extended text (above), 1 camera, 2 extended text, 3 standard text.
    const Clip above = textClip("above", RenderMode::Extended);
    CameraSettings s;
    s.x = 200;
    s.rotationY = 20;
    s.zoom = 1.5;
    const Clip cam = cameraClip(s);
    const Clip below = textClip("below", RenderMode::Extended);
    const Clip flat = textClip("flat", RenderMode::Standard);
    std::vector<std::size_t> video;
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        if (tl.tracks[i].kind == TrackKind::Video) {
            video.push_back(i);
        }
    }
    tl.tracks[video[0]].clips.push_back(above);
    tl.tracks[video[1]].clips.push_back(cam);
    tl.tracks[video[2]].clips.push_back(below);
    tl.tracks[video[3]].clips.push_back(flat);

    const CameraView view = cameraViewFor(s, 0.5, 960, 540);
    const CameraView none = defaultCameraView(0.5, 960, 540);
    FramePlan plan = buildFramePlan(p, 0, 960, 540);
    CHECK(plan.camera == cam.id);
    REQUIRE(plan.layers.size() == 3); // the camera itself is not drawn
    CHECK(plan.layers[0].clip == above.id);
    CHECK(plan.layers[0].space->view == none.view); // above the camera: not filmed
    CHECK(plan.layers[1].clip == below.id);
    CHECK(plan.layers[1].space->view == view.view);
    CHECK(plan.layers[1].space->projection == view.projection);
    CHECK_FALSE(plan.layers[2].space); // standard drawing: never filmed

    // Disabled camera, hidden camera track, outside the camera's time: default camera.
    tl.tracks[video[1]].clips[0].enabled = false;
    plan = buildFramePlan(p, 0, 960, 540);
    CHECK_FALSE(plan.camera);
    CHECK(plan.layers[1].space->view == none.view);
    tl.tracks[video[1]].clips[0].enabled = true;
    tl.tracks[video[1]].visible = false;
    CHECK_FALSE(buildFramePlan(p, 0, 960, 540).camera);
    tl.tracks[video[1]].visible = true;
    tl.tracks[video[1]].clips[0].duration = 10;
    tl.tracks[video[2]].clips[0].duration = 30;
    CHECK(buildFramePlan(p, 9, 960, 540).camera == cam.id);
    CHECK_FALSE(buildFramePlan(p, 10, 960, 540).camera);

    // Two cameras: the one on the upper track wins.
    CameraSettings other;
    other.z = -3000;
    const Clip upper = cameraClip(other);
    tl.tracks[video[0]].clips.clear();
    tl.tracks[video[0]].clips.push_back(upper);
    plan = buildFramePlan(p, 5, 960, 540);
    CHECK(plan.camera == upper.id);
    REQUIRE(plan.layers.size() == 2);
    CHECK(plan.layers[0].space->view == cameraViewFor(other, 0.5, 960, 540).view);
}

TEST_CASE("camera: moving and zooming changes the picture as expected", "[camera][camera-object][phase3]")
{
    const RgbaImage white = solid(100, 100, 255, 255, 255);
    auto drawWith = [&](const CameraSettings& s) {
        Placement3D pl = defaultPlacement(Transform{}, 1.0, 480, 270);
        const CameraView v = cameraViewFor(s, 1.0, 480, 270);
        pl.view = v.view;
        pl.projection = v.projection;
        RgbaImage canvas(480, 270, 0, 0, 0, 255);
        compositeProjected(canvas, white, pl, 0, 0, 1.0);
        return drawnBox(canvas);
    };
    const auto base = drawWith(CameraSettings{});
    CHECK(base[2] - base[0] + 1 == 100);
    // Zoom 200%: twice the size, same centre.
    CameraSettings z;
    z.zoom = 2.0;
    const auto zoomed = drawWith(z);
    CHECK(std::abs(zoomed[2] - zoomed[0] + 1 - 200) <= 1);
    // Camera moved right by 50: the object moves left by 50 (it is at the screen plane).
    CameraSettings m;
    m.x = 50;
    const auto moved = drawWith(m);
    CHECK(moved[0] == base[0] - 50);
    // Camera twice as far: half size.
    CameraSettings far;
    far.z = -2048;
    const auto small = drawWith(far);
    CHECK(std::abs(small[2] - small[0] + 1 - 50) <= 1);
}

TEST_CASE("frame plan: target layer count and excluded objects", "[camera][camera-targets][phase4]")
{
    Project p;
    videoTracks(p, 4);
    auto& tl = p.mainScene().timeline;
    std::vector<std::size_t> video;
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        if (tl.tracks[i].kind == TrackKind::Video) {
            video.push_back(i);
        }
    }
    CameraSettings s;
    s.x = 300;
    s.targetLayers = 1; // only layer 2
    tl.tracks[video[0]].clips.push_back(cameraClip(s));
    const Clip near = textClip("near", RenderMode::Extended);
    const Clip far = textClip("far", RenderMode::Extended);
    Clip excluded = textClip("excluded", RenderMode::Extended);
    tl.tracks[video[1]].clips.push_back(near);
    tl.tracks[video[2]].clips.push_back(far);
    tl.tracks[video[3]].clips.push_back(excluded);

    const CameraView cam = cameraViewFor(s, 0.5, 960, 540);
    const CameraView none = defaultCameraView(0.5, 960, 540);
    FramePlan plan = buildFramePlan(p, 0, 960, 540);
    REQUIRE(plan.layers.size() == 3);
    CHECK(plan.layers[0].space->view == cam.view);  // layer 2: in range
    CHECK(plan.layers[1].space->view == none.view); // layer 3: outside
    CHECK(plan.layers[2].space->view == none.view); // layer 4: outside

    // All below, with the last object excluded.
    tl.tracks[video[0]].clips[0].camera.targetLayers = 0;
    REQUIRE(edit::setCameraExcluded(tl, excluded.id, true));
    plan = buildFramePlan(p, 0, 960, 540);
    CHECK(plan.layers[0].space->view == cam.view);
    CHECK(plan.layers[1].space->view == cam.view);
    CHECK(plan.layers[2].space->view == none.view);
}

TEST_CASE("frame plan: an animated camera is evaluated at every frame", "[camera][camera-animation][phase6]")
{
    Project p;
    auto& tl = p.mainScene().timeline;
    Clip cam = cameraClip(CameraSettings{}, 10, 100); // starts at frame 10
    tl.tracks[0].clips.push_back(cam);
    tl.tracks[1].clips.push_back(textClip("x", RenderMode::Extended, 0, 200));
    REQUIRE(edit::setKeyframe(tl, cam.id, param::kCameraX, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, cam.id, param::kCameraX, {40, 400.0, Interpolation::Smooth}));
    REQUIRE(edit::setKeyframe(tl, cam.id, param::kCameraZoom, {20, 2.0}));

    for (std::int64_t frame : {10, 25, 30, 50, 80}) {
        const FramePlan plan = buildFramePlan(p, frame, 960, 540);
        REQUIRE(plan.layers.size() == 1);
        const CameraSettings expected = cameraSettingsAt(*tl.findClip(cam.id), static_cast<double>(frame - 10));
        const CameraView v = cameraViewFor(expected, 0.5, 960, 540);
        CHECK(plan.layers[0].space->view == v.view);
        CHECK(plan.layers[0].space->projection == v.projection);
    }
    // Seeking back and forth gives the same plan (no state).
    CHECK(buildFramePlan(p, 30, 960, 540) == buildFramePlan(p, 30, 960, 540));
    CHECK(buildFramePlan(p, 30, 960, 540).layers[0].space->view != buildFramePlan(p, 40, 960, 540).layers[0].space->view);
}
