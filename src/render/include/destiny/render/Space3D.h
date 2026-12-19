#pragma once

#include "destiny/core/Image.h"
#include "destiny/model/Project.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

// 3D space for extended drawing (拡張描画). Pure math plus CPU compositing;
// no graphics API, so the preview and the export share it.
//
// Spaces (docs/CAMERA.md):
//   object  the picture's plane: canvas pixels relative to the picture centre
//   world   canvas pixels, origin at the canvas centre, X right, Y down,
//           Z away from the viewer; the screen is the plane Z = 0
//   eye     the camera at the origin looking along +Z (X right, Y down)
// model: object -> world, view: world -> eye, projection: eye -> screen.
// The default camera stands at (0, 0, -1024 project px) looking at the
// origin with focal length 1024: a point at Z = 0 appears exactly where
// standard drawing would put it.

namespace destiny::render {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    friend bool operator==(const Vec3&, const Vec3&) = default;
};

[[nodiscard]] Vec3 operator+(const Vec3& a, const Vec3& b);
[[nodiscard]] Vec3 operator-(const Vec3& a, const Vec3& b);
[[nodiscard]] Vec3 operator*(const Vec3& a, double s);
[[nodiscard]] double dot(const Vec3& a, const Vec3& b);
[[nodiscard]] Vec3 cross(const Vec3& a, const Vec3& b);
[[nodiscard]] double length(const Vec3& a);
/// Unit vector; nullopt for (near) zero vectors.
[[nodiscard]] std::optional<Vec3> normalized(const Vec3& a);

/// Homogeneous result of a full 4x4 product.
struct Vec4 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

/// 4x4 matrix, row-major (m[row * 4 + column]), acting on column vectors.
struct Mat4 {
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    [[nodiscard]] static Mat4 identity() { return {}; }
    [[nodiscard]] static Mat4 translation(double x, double y, double z);
    [[nodiscard]] static Mat4 scaling(double x, double y, double z);
    /// Rotations by degrees. With Y down, a positive Z rotation turns
    /// clockwise on screen (like standard drawing); a positive X rotation
    /// tilts the top towards the viewer; a positive Y rotation brings the
    /// right side towards the viewer.
    [[nodiscard]] static Mat4 rotationX(double degrees);
    [[nodiscard]] static Mat4 rotationY(double degrees);
    [[nodiscard]] static Mat4 rotationZ(double degrees);
    /// Matrix with the given columns as its 3x3 part and `t` as translation.
    [[nodiscard]] static Mat4 fromBasis(const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& t = {});

    [[nodiscard]] double at(int row, int column) const { return m[static_cast<std::size_t>(row * 4 + column)]; }
    [[nodiscard]] Vec3 transformPoint(const Vec3& p) const;   ///< affine (bottom row ignored)
    [[nodiscard]] Vec3 transformVector(const Vec3& v) const;  ///< without translation
    [[nodiscard]] Vec4 transform(const Vec4& v) const;        ///< full product
    /// Inverse of a rotation + translation (no scale): R^T, -R^T t.
    [[nodiscard]] Mat4 rigidInverse() const;

    friend Mat4 operator*(const Mat4& a, const Mat4& b);
    friend bool operator==(const Mat4&, const Mat4&) = default;
};

/// Focal length and camera distance of the default view, in project pixels
/// (AviUtl's default).
inline constexpr double kDefaultFocalLength = 1024.0;

/// Rotation of extended drawing: X first, then Y, then Z (R = Rz * Ry * Rx).
/// Also the rotation of a camera pose.
[[nodiscard]] Mat4 rotationXYZ(double degreesX, double degreesY, double degreesZ);
[[nodiscard]] Mat4 objectRotation(const model::Transform& t);

/// Model matrix of a flat object: object space (canvas pixels relative to
/// the picture centre, X/Y scale already applied — the layer image is drawn
/// at its scaled size) -> world.
///   world = canvasScale * (P + R * S * (p - A))
/// with P = (x, y, z), A the anchor, S the scales, p in project pixels.
[[nodiscard]] Mat4 planeModelMatrix(const model::Transform& t, double canvasScale);

/// View matrices (world -> eye). A camera at `position` turned by rotations
/// (X, then Y, then Z, like objects): unturned it looks along +Z with Y down.
[[nodiscard]] Mat4 viewMatrix(const Vec3& position, double degreesX, double degreesY, double degreesZ);
/// A camera at `eye` looking at `target`, turned clockwise by `rollDegrees`
/// around its viewing direction (so the picture turns counter-clockwise on
/// screen, as with a real camera). Screen-down stays as close
/// to world +Y as possible. nullopt when eye == target.
[[nodiscard]] std::optional<Mat4> lookAtMatrix(const Vec3& eye, const Vec3& target, double rollDegrees = 0.0);
/// The default camera for a canvas scale: at (0, 0, -1024 x scale), unturned.
[[nodiscard]] Mat4 defaultViewMatrix(double canvasScale);

/// Projection (eye -> screen): focal length in canvas pixels and the screen
/// point the viewing direction goes through.
struct Perspective {
    double focal = kDefaultFocalLength;
    double centerX = 0.0;
    double centerY = 0.0;
    friend bool operator==(const Perspective&, const Perspective&) = default;
};

/// Focal length for a horizontal angle of view across a canvas width.
[[nodiscard]] double focalForFieldOfView(double horizontalDegrees, double canvasWidth);
[[nodiscard]] double fieldOfViewForFocal(double focal, double canvasWidth);

/// Points closer to the eye than this (canvas pixels) are not drawn.
inline constexpr double kNearDistance = 1.0;

/// The projection as a 4x4 matrix (for GPU use and tests): clip = P * eye,
/// screen = clip.xy / clip.w, clip.w = eye depth; clip.z / clip.w maps
/// [near, far] to [0, 1].
[[nodiscard]] Mat4 projectionMatrix(const Perspective& projection, double nearDistance = kNearDistance,
                                    double farDistance = 1e7);

/// Screen position of an eye-space point; nullopt closer than kNearDistance.
[[nodiscard]] std::optional<std::array<double, 2>> projectPoint(const Perspective& projection, const Vec3& eye);

/// Where and how an extended layer is drawn.
struct Placement3D {
    Mat4 model;             ///< object -> world
    Mat4 view;              ///< world -> eye
    Perspective projection; ///< eye -> screen
    Vec3 position;          ///< world point the object's anchor sits at
    friend bool operator==(const Placement3D&, const Placement3D&) = default;

    [[nodiscard]] Mat4 modelView() const { return view * model; }
};

/// The camera part of a placement: view and projection.
struct CameraView {
    Mat4 view;
    Perspective projection;
    friend bool operator==(const CameraView&, const CameraView&) = default;
};

/// The default camera on a canvas (no camera control object).
[[nodiscard]] CameraView defaultCameraView(double canvasScale, int canvasWidth, int canvasHeight);
/// The camera of a camera control object: position and rotation (or the
/// target, with the Z rotation as roll), focal length x zoom. Falls back to
/// the rotation when the target is at the camera's position.
[[nodiscard]] CameraView cameraViewFor(const model::CameraSettings& camera, double canvasScale, int canvasWidth,
                                       int canvasHeight);

/// Placement of an extended object on a canvas of the given size, seen by
/// the default camera.
[[nodiscard]] Placement3D defaultPlacement(const model::Transform& t, double canvasScale, int canvasWidth,
                                           int canvasHeight);

/// Screen corners (x0, y0, ... in the order top-left, top-right,
/// bottom-right, bottom-left) of a picture of width x height whose centre is
/// at (offsetX, offsetY) in the object's plane; nullopt when a corner is
/// closer than the near distance.
[[nodiscard]] std::optional<std::array<double, 8>> projectedQuad(const Placement3D& placement, double width,
                                                                 double height, double offsetX = 0.0,
                                                                 double offsetY = 0.0);

/// Eye-space depth of an object-space point.
[[nodiscard]] double eyeDepth(const Placement3D& placement, double offsetX = 0.0, double offsetY = 0.0);

/// Canvas pixels per world pixel (moving parallel to the screen) at the
/// object's position: focal / depth. 0 when the position is not in front.
[[nodiscard]] double depthScale(const Placement3D& placement);

/// Per-pixel eye depth of what has been drawn (infinity = nothing yet).
struct DepthBuffer {
    DepthBuffer(int w, int h);
    int width = 0;
    int height = 0;
    std::vector<float> depth;
};

/// Pixels at least this opaque hide what lies behind them in a DepthBuffer;
/// fainter ones are drawn but let farther pixels through (docs/CAMERA.md).
inline constexpr double kDepthWriteAlpha = 0.5;

/// Mipmapping: a picture shrunk on screen to half its size or less is drawn
/// from a reduced copy (each level halves it, averaging 2x2 pixels), chosen
/// by the plane's longest projected edges so no part gets blurrier than 1:1.
inline constexpr int kMaxMipLevels = 8;
[[nodiscard]] int minificationLevel(const Placement3D& placement, int width, int height, double offsetX = 0.0,
                                    double offsetY = 0.0);
/// Half size (rounded up), averaging 2x2 pixels in premultiplied form.
[[nodiscard]] RgbaImage halveImage(const RgbaImage& picture);

/// Draws a straight-alpha picture as a plane in perspective: every canvas
/// pixel is traced back onto the plane (so parts behind the viewer are
/// clipped exactly), sampled bilinearly, and composited "over" in the same
/// premultiplied form as compositeTransformed. Both sides are visible.
/// With a depth buffer, pixels behind what is already drawn are skipped and
/// opaque pixels record their depth.
void compositeProjected(RgbaImage& canvas, const RgbaImage& picture, const Placement3D& placement,
                        double offsetX, double offsetY, double opacity, DepthBuffer* depth = nullptr);

/// One plane of a 3D group.
struct ScenePlane {
    const RgbaImage* picture = nullptr;
    Placement3D placement;
    double offsetX = 0.0;
    double offsetY = 0.0;
    double opacity = 1.0;
};

/// Draws planes that share one 3D space so that nearer ones hide farther
/// ones, also where planes cross: back to front by the depth of each
/// picture's centre (ties keep the given order), with a depth buffer.
/// Returns the indices in the order drawn.
std::vector<std::size_t> compositeScene(RgbaImage& canvas, const std::vector<ScenePlane>& planes);

} // namespace destiny::render
