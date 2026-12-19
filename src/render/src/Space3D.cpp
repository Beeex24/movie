#include "destiny/render/Space3D.h"

#include "destiny/render/Parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace destiny::render {

namespace {

constexpr double kPi = 3.14159265358979323846;

double radians(double degrees)
{
    // Exact quarter turns keep axis-aligned objects free of rounding noise.
    return std::fmod(degrees, 360.0) * kPi / 180.0;
}

void sinCos(double degrees, double* s, double* c)
{
    const double r = std::fmod(degrees, 360.0);
    const double a = r < 0 ? r + 360.0 : r;
    if (a == 0.0) {
        *s = 0.0, *c = 1.0;
    } else if (a == 90.0) {
        *s = 1.0, *c = 0.0;
    } else if (a == 180.0) {
        *s = 0.0, *c = -1.0;
    } else if (a == 270.0) {
        *s = -1.0, *c = 0.0;
    } else {
        *s = std::sin(radians(degrees));
        *c = std::cos(radians(degrees));
    }
}

/// 3x3 matrix inverse (row-major); false when singular.
bool invert3(const double a[9], double out[9])
{
    const double c00 = a[4] * a[8] - a[5] * a[7];
    const double c01 = a[5] * a[6] - a[3] * a[8];
    const double c02 = a[3] * a[7] - a[4] * a[6];
    const double det = a[0] * c00 + a[1] * c01 + a[2] * c02;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        return false;
    }
    const double inv = 1.0 / det;
    out[0] = c00 * inv;
    out[1] = (a[2] * a[7] - a[1] * a[8]) * inv;
    out[2] = (a[1] * a[5] - a[2] * a[4]) * inv;
    out[3] = c01 * inv;
    out[4] = (a[0] * a[8] - a[2] * a[6]) * inv;
    out[5] = (a[2] * a[3] - a[0] * a[5]) * inv;
    out[6] = c02 * inv;
    out[7] = (a[1] * a[6] - a[0] * a[7]) * inv;
    out[8] = (a[0] * a[4] - a[1] * a[3]) * inv;
    return true;
}

} // namespace

Mat4 Mat4::translation(double x, double y, double z)
{
    Mat4 r;
    r.m[3] = x;
    r.m[7] = y;
    r.m[11] = z;
    return r;
}

Mat4 Mat4::scaling(double x, double y, double z)
{
    Mat4 r;
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
}

Mat4 Mat4::rotationX(double degrees)
{
    double s = 0, c = 1;
    sinCos(degrees, &s, &c);
    Mat4 r;
    r.m[5] = c;
    r.m[6] = -s;
    r.m[9] = s;
    r.m[10] = c;
    return r;
}

Mat4 Mat4::rotationY(double degrees)
{
    double s = 0, c = 1;
    sinCos(degrees, &s, &c);
    Mat4 r;
    r.m[0] = c;
    r.m[2] = s;
    r.m[8] = -s;
    r.m[10] = c;
    return r;
}

Mat4 Mat4::rotationZ(double degrees)
{
    double s = 0, c = 1;
    sinCos(degrees, &s, &c);
    Mat4 r;
    r.m[0] = c;
    r.m[1] = -s;
    r.m[4] = s;
    r.m[5] = c;
    return r;
}

Mat4 Mat4::fromBasis(const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& t)
{
    Mat4 r;
    r.m = {x.x, y.x, z.x, t.x, x.y, y.y, z.y, t.y, x.z, y.z, z.z, t.z, 0, 0, 0, 1};
    return r;
}

Mat4 operator*(const Mat4& a, const Mat4& b)
{
    Mat4 r;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) {
                sum += a.at(i, k) * b.at(k, j);
            }
            r.m[static_cast<std::size_t>(i * 4 + j)] = sum;
        }
    }
    return r;
}

Vec3 Mat4::transformPoint(const Vec3& p) const
{
    return {at(0, 0) * p.x + at(0, 1) * p.y + at(0, 2) * p.z + at(0, 3),
            at(1, 0) * p.x + at(1, 1) * p.y + at(1, 2) * p.z + at(1, 3),
            at(2, 0) * p.x + at(2, 1) * p.y + at(2, 2) * p.z + at(2, 3)};
}

Vec3 Mat4::transformVector(const Vec3& v) const
{
    return {at(0, 0) * v.x + at(0, 1) * v.y + at(0, 2) * v.z, at(1, 0) * v.x + at(1, 1) * v.y + at(1, 2) * v.z,
            at(2, 0) * v.x + at(2, 1) * v.y + at(2, 2) * v.z};
}

Vec4 Mat4::transform(const Vec4& v) const
{
    Vec4 r;
    double* out[4] = {&r.x, &r.y, &r.z, &r.w};
    for (int i = 0; i < 4; ++i) {
        *out[i] = at(i, 0) * v.x + at(i, 1) * v.y + at(i, 2) * v.z + at(i, 3) * v.w;
    }
    return r;
}

Mat4 Mat4::rigidInverse() const
{
    Mat4 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            r.m[static_cast<std::size_t>(i * 4 + j)] = at(j, i);
        }
    }
    const Vec3 t{at(0, 3), at(1, 3), at(2, 3)};
    const Vec3 inv = r.transformVector(t);
    r.m[3] = -inv.x;
    r.m[7] = -inv.y;
    r.m[11] = -inv.z;
    return r;
}

Vec3 operator+(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 operator-(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 operator*(const Vec3& a, double s)
{
    return {a.x * s, a.y * s, a.z * s};
}

double dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double length(const Vec3& a)
{
    return std::sqrt(dot(a, a));
}

std::optional<Vec3> normalized(const Vec3& a)
{
    const double l = length(a);
    if (!(l > 1e-12) || !std::isfinite(l)) {
        return std::nullopt;
    }
    return a * (1.0 / l);
}

Mat4 rotationXYZ(double degreesX, double degreesY, double degreesZ)
{
    return Mat4::rotationZ(degreesZ) * Mat4::rotationY(degreesY) * Mat4::rotationX(degreesX);
}

Mat4 objectRotation(const model::Transform& t)
{
    return rotationXYZ(t.rotationX, t.rotationY, t.rotation);
}

Mat4 planeModelMatrix(const model::Transform& t, double canvasScale)
{
    const double s = canvasScale;
    return Mat4::translation(t.x * s, t.y * s, t.z * s) * objectRotation(t) *
           Mat4::translation(-t.anchorX * t.scaleX * s, -t.anchorY * t.scaleY * s, -t.anchorZ * t.scaleZ * s);
}

Mat4 viewMatrix(const Vec3& position, double degreesX, double degreesY, double degreesZ)
{
    return (Mat4::translation(position.x, position.y, position.z) * rotationXYZ(degreesX, degreesY, degreesZ))
        .rigidInverse();
}

std::optional<Mat4> lookAtMatrix(const Vec3& eye, const Vec3& target, double rollDegrees)
{
    const auto forward = normalized(target - eye);
    if (!forward) {
        return std::nullopt;
    }
    // Screen-right from "down" (world +Y) x forward; looking straight up or
    // down, use world X instead.
    auto right = normalized(cross({0, 1, 0}, *forward));
    if (!right) {
        right = normalized(Vec3{1, 0, 0} - *forward * forward->x);
        if (!right) {
            right = Vec3{0, 0, 1};
        }
    }
    const Vec3 down = cross(*forward, *right);
    const Mat4 camera = Mat4::fromBasis(*right, down, *forward, eye) * Mat4::rotationZ(rollDegrees);
    return camera.rigidInverse();
}

Mat4 defaultViewMatrix(double canvasScale)
{
    return Mat4::translation(0, 0, kDefaultFocalLength * canvasScale);
}

double focalForFieldOfView(double horizontalDegrees, double canvasWidth)
{
    const double half = std::clamp(horizontalDegrees, 0.01, 179.99) * kPi / 360.0;
    return canvasWidth / 2.0 / std::tan(half);
}

double fieldOfViewForFocal(double focal, double canvasWidth)
{
    return 2.0 * std::atan(canvasWidth / 2.0 / std::max(1e-9, focal)) * 180.0 / kPi;
}

Mat4 projectionMatrix(const Perspective& p, double nearDistance, double farDistance)
{
    const double a = farDistance / (farDistance - nearDistance);
    const double b = nearDistance * farDistance / (nearDistance - farDistance);
    Mat4 r;
    r.m = {p.focal, 0, p.centerX, 0, 0, p.focal, p.centerY, 0, 0, 0, a, b, 0, 0, 1, 0};
    return r;
}

CameraView defaultCameraView(double canvasScale, int canvasWidth, int canvasHeight)
{
    return {defaultViewMatrix(canvasScale), {kDefaultFocalLength * canvasScale, canvasWidth / 2.0, canvasHeight / 2.0}};
}

CameraView cameraViewFor(const model::CameraSettings& c, double canvasScale, int canvasWidth, int canvasHeight)
{
    const double s = canvasScale;
    const Vec3 eye{c.x * s, c.y * s, c.z * s};
    CameraView v;
    std::optional<Mat4> look;
    if (c.useTarget) {
        look = lookAtMatrix(eye, {c.targetX * s, c.targetY * s, c.targetZ * s}, c.rotationZ);
    }
    v.view = look ? *look : viewMatrix(eye, c.rotationX, c.rotationY, c.rotationZ);
    v.projection = {c.focalLength * c.zoom * s, canvasWidth / 2.0, canvasHeight / 2.0};
    return v;
}

Placement3D defaultPlacement(const model::Transform& t, double canvasScale, int canvasWidth, int canvasHeight)
{
    Placement3D p;
    p.model = planeModelMatrix(t, canvasScale);
    const CameraView cam = defaultCameraView(canvasScale, canvasWidth, canvasHeight);
    p.view = cam.view;
    p.projection = cam.projection;
    p.position = {t.x * canvasScale, t.y * canvasScale, t.z * canvasScale};
    return p;
}

std::optional<std::array<double, 2>> projectPoint(const Perspective& projection, const Vec3& eye)
{
    if (!(eye.z >= kNearDistance)) {
        return std::nullopt;
    }
    const double k = projection.focal / eye.z;
    return std::array<double, 2>{projection.centerX + eye.x * k, projection.centerY + eye.y * k};
}

std::optional<std::array<double, 8>> projectedQuad(const Placement3D& placement, double width, double height,
                                                   double offsetX, double offsetY)
{
    const double hw = width / 2.0;
    const double hh = height / 2.0;
    const Vec3 corners[4] = {{offsetX - hw, offsetY - hh, 0},
                             {offsetX + hw, offsetY - hh, 0},
                             {offsetX + hw, offsetY + hh, 0},
                             {offsetX - hw, offsetY + hh, 0}};
    const Mat4 mv = placement.modelView();
    std::array<double, 8> out{};
    for (int i = 0; i < 4; ++i) {
        const auto p = projectPoint(placement.projection, mv.transformPoint(corners[i]));
        if (!p) {
            return std::nullopt;
        }
        out[static_cast<std::size_t>(i * 2)] = (*p)[0];
        out[static_cast<std::size_t>(i * 2 + 1)] = (*p)[1];
    }
    return out;
}

double eyeDepth(const Placement3D& placement, double offsetX, double offsetY)
{
    return placement.modelView().transformPoint({offsetX, offsetY, 0}).z;
}

double depthScale(const Placement3D& placement)
{
    const double depth = placement.view.transformPoint(placement.position).z;
    return depth >= kNearDistance ? placement.projection.focal / depth : 0.0;
}

DepthBuffer::DepthBuffer(int w, int h)
    : width(std::max(0, w)), height(std::max(0, h)),
      depth(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), std::numeric_limits<float>::infinity())
{
}

RgbaImage halveImage(const RgbaImage& src)
{
    const int w = std::max(1, (src.width + 1) / 2);
    const int h = std::max(1, (src.height + 1) / 2);
    RgbaImage out(w, h, 0, 0, 0, 0);
    parallelFor(h, 32, [&](int r0, int r1) {
        for (int y = r0; y < r1; ++y) {
            const std::uint8_t* rowA = src.pixel(0, std::min(src.height - 1, 2 * y));
            const std::uint8_t* rowB = src.pixel(0, std::min(src.height - 1, 2 * y + 1));
            std::uint8_t* d = out.pixel(0, y);
            for (int x = 0; x < w; ++x, d += 4) {
                const int x1 = std::min(src.width - 1, 2 * x + 1);
                const std::uint8_t* q[4] = {rowA + 8 * x, rowA + 4 * x1, rowB + 8 * x, rowB + 4 * x1};
                // Average in premultiplied form so transparent pixels do not darken edges.
                const int a = q[0][3] + q[1][3] + q[2][3] + q[3][3];
                d[3] = static_cast<std::uint8_t>((a + 2) / 4);
                if (a == 1020) { // all opaque (the usual case)
                    for (int c = 0; c < 3; ++c) {
                        d[c] = static_cast<std::uint8_t>((q[0][c] + q[1][c] + q[2][c] + q[3][c] + 2) / 4);
                    }
                } else if (a > 0) {
                    for (int c = 0; c < 3; ++c) {
                        const int v = q[0][c] * q[0][3] + q[1][c] * q[1][3] + q[2][c] * q[2][3] + q[3][c] * q[3][3];
                        d[c] = static_cast<std::uint8_t>((v + a / 2) / a);
                    }
                }
            }
        }
    });
    return out;
}

int minificationLevel(const Placement3D& placement, int width, int height, double offsetX, double offsetY)
{
    const auto q = projectedQuad(placement, width, height, offsetX, offsetY);
    if (!q) {
        // Reaches the camera (a floor): the far part may be reduced any amount.
        return kMaxMipLevels;
    }
    auto len = [&](int i, int j) {
        return std::hypot((*q)[static_cast<std::size_t>(i * 2)] - (*q)[static_cast<std::size_t>(j * 2)],
                          (*q)[static_cast<std::size_t>(i * 2 + 1)] - (*q)[static_cast<std::size_t>(j * 2 + 1)]);
    };
    // The farthest (shortest) edges decide: the most reduced part of the plane.
    const double sx = std::min(len(0, 1), len(3, 2)) / std::max(1, width);
    const double sy = std::min(len(0, 3), len(1, 2)) / std::max(1, height);
    const double scale = std::min(sx, sy);
    if (scale > 0.5) {
        return 0;
    }
    if (!(scale > 0.0)) {
        return kMaxMipLevels;
    }
    return std::clamp(static_cast<int>(std::ceil(std::log2(1.0 / scale))), 0, kMaxMipLevels);
}

namespace {

/// Draws the picture (levels[0], with reduced copies levels[1..]) stretched
/// over a plane of planeWidth x planeHeight. Each screen pixel reads the level
/// matching how many picture pixels it covers, blending the two nearest
/// levels (trilinear filtering), so oblique planes do not shimmer either.
void drawPlane(RgbaImage& canvas, const std::vector<const RgbaImage*>& levels, double planeWidth, double planeHeight,
               const Placement3D& placement, double offsetX, double offsetY, double opacity, DepthBuffer* depthBuffer)
{
    const Perspective& view = placement.projection;
    const double f = view.focal;
    if (!(f > 0.0) || !std::isfinite(f)) {
        return;
    }
    // Plane: X(a, b) = O + a U + b V in eye space, with
    // (a, b) the point of the picture relative to its centre. Screen:
    //   (sx * z, sy * z, z) = H (a, b, 1),  H = K [U V O],  K = [f 0 cx; 0 f cy; 0 0 1]
    // so H^-1 (sx, sy, 1) = (a, b, 1) / z: one 3x3 product per pixel.
    const Mat4 mv = placement.modelView();
    const Vec3 u = mv.transformVector({1, 0, 0});
    const Vec3 v = mv.transformVector({0, 1, 0});
    const Vec3 o = mv.transformPoint({offsetX, offsetY, 0});
    const double h[9] = {f * u.x + view.centerX * u.z, f * v.x + view.centerX * v.z, f * o.x + view.centerX * o.z,
                         f * u.y + view.centerY * u.z, f * v.y + view.centerY * v.z, f * o.y + view.centerY * o.z,
                         u.z,                          v.z,                          o.z};
    double hi[9];
    if (!invert3(h, hi)) {
        return; // seen exactly edge-on: nothing visible
    }

    // Pixels to visit: the projected corners, or everything when the plane
    // crosses the near plane (it may then cover any part of the screen).
    int x0 = 0, y0 = 0, x1 = canvas.width - 1, y1 = canvas.height - 1;
    if (const auto quad = projectedQuad(placement, planeWidth, planeHeight, offsetX, offsetY)) {
        double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
        for (int i = 0; i < 4; ++i) {
            minX = std::min(minX, (*quad)[static_cast<std::size_t>(i * 2)]);
            maxX = std::max(maxX, (*quad)[static_cast<std::size_t>(i * 2)]);
            minY = std::min(minY, (*quad)[static_cast<std::size_t>(i * 2 + 1)]);
            maxY = std::max(maxY, (*quad)[static_cast<std::size_t>(i * 2 + 1)]);
        }
        if (!(maxX >= 0 && maxY >= 0 && minX <= canvas.width && minY <= canvas.height)) {
            return;
        }
        x0 = std::max(0, static_cast<int>(std::floor(minX)) - 1);
        y0 = std::max(0, static_cast<int>(std::floor(minY)) - 1);
        x1 = std::min(canvas.width - 1, static_cast<int>(std::ceil(maxX)) + 1);
        y1 = std::min(canvas.height - 1, static_cast<int>(std::ceil(maxY)) + 1);
    }
    if (x1 < x0 || y1 < y0) {
        return;
    }
    if (depthBuffer && (depthBuffer->width != canvas.width || depthBuffer->height != canvas.height)) {
        depthBuffer = nullptr; // mismatched buffer: draw without depth rather than out of bounds
    }

    const double op = std::clamp(opacity, 0.0, 1.0);
    const double hw = planeWidth / 2.0;
    const double hh = planeHeight / 2.0;
    const RgbaImage& picture = *levels.front();
    const int lastLevel = static_cast<int>(levels.size()) - 1;
    const double maxInvDepth = 1.0 / kNearDistance;
    struct Level {
        const std::uint8_t* base;
        int w;
        int h;
        std::size_t stride;
        double toX; ///< level pixels per plane pixel
        double toY;
    };
    std::vector<Level> lv;
    lv.reserve(levels.size());
    for (const RgbaImage* img : levels) {
        lv.push_back({img->pixels.data(), img->width, img->height, static_cast<std::size_t>(img->width) * 4,
                      img->width / planeWidth, img->height / planeHeight});
    }
    // Premultiplied bilinear sample of level `l` at plane point (a, b) relative
    // to the top-left corner: s[0..2] in 0..255, s[3] in 0..1.
    auto sample = [&lv](int l, double a, double b, double s[4]) __attribute__((always_inline)) {
        const Level& L = lv[static_cast<std::size_t>(l)];
        const double pu = a * L.toX - 0.5;
        const double pv = b * L.toY - 0.5;
        s[0] = s[1] = s[2] = s[3] = 0.0;
        if (!(pu >= -1.0 && pv >= -1.0 && pu <= L.w && pv <= L.h)) {
            return;
        }
        const int ix = static_cast<int>(std::floor(pu));
        const int iy = static_cast<int>(std::floor(pv));
        const double fx = pu - ix;
        const double fy = pv - iy;
        const double wgt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
        if (ix >= 0 && iy >= 0 && ix + 1 < L.w && iy + 1 < L.h) {
            const std::uint8_t* p0 = L.base + static_cast<std::size_t>(iy) * L.stride + static_cast<std::size_t>(ix) * 4;
            const std::uint8_t* p[4] = {p0, p0 + 4, p0 + L.stride, p0 + L.stride + 4};
            for (int k = 0; k < 4; ++k) {
                const double wa = wgt[k] * p[k][3] * (1.0 / 255.0);
                s[0] += wa * p[k][0];
                s[1] += wa * p[k][1];
                s[2] += wa * p[k][2];
                s[3] += wa;
            }
            return;
        }
        const int tx[4] = {ix, ix + 1, ix, ix + 1};
        const int ty[4] = {iy, iy, iy + 1, iy + 1};
        for (int k = 0; k < 4; ++k) {
            if (tx[k] < 0 || ty[k] < 0 || tx[k] >= L.w || ty[k] >= L.h) {
                continue; // outside the picture: transparent
            }
            const std::uint8_t* p =
                L.base + static_cast<std::size_t>(ty[k]) * L.stride + static_cast<std::size_t>(tx[k]) * 4;
            const double wa = wgt[k] * p[3] * (1.0 / 255.0);
            s[0] += wa * p[0];
            s[1] += wa * p[1];
            s[2] += wa * p[2];
            s[3] += wa;
        }
    };
    // Picture pixels per plane pixel at level 0 (to measure the footprint).
    const double densityX = picture.width / planeWidth;
    const double densityY = picture.height / planeHeight;

    parallelFor(y1 - y0 + 1, 16, [&](int r0, int r1) {
        for (int y = y0 + r0; y < y0 + r1; ++y) {
            std::uint8_t* dst = canvas.pixel(x0, y);
            float* zrow = depthBuffer ? depthBuffer->depth.data() +
                                            static_cast<std::size_t>(y) * static_cast<std::size_t>(canvas.width)
                                      : nullptr;
            const double sy = y + 0.5;
            const double sx0 = x0 + 0.5;
            // Homogeneous coordinates step linearly along the row.
            double qa = hi[0] * sx0 + hi[1] * sy + hi[2];
            double qb = hi[3] * sx0 + hi[4] * sy + hi[5];
            double qw = hi[6] * sx0 + hi[7] * sy + hi[8];
            for (int x = x0; x <= x1; ++x, dst += 4, qa += hi[0], qb += hi[3], qw += hi[6]) {
                if (!(qw > 0.0) || qw > maxInvDepth) {
                    continue; // behind the eye or too close
                }
                const double z = 1.0 / qw;
                // Behind something already drawn (coplanar: the later one wins).
                if (zrow && z > static_cast<double>(zrow[x]) * (1.0 + 1e-6) + 1e-6) {
                    continue;
                }
                const double a = qa * z + hw; // from the plane's top-left corner
                const double b = qb * z + hh;
                double s[4];
                double lod = 0.0;
                if (lastLevel > 0) {
                    // Footprint of this screen pixel in level-0 picture pixels:
                    // derivatives of (a, b) along the screen axes.
                    const double z2 = z * z;
                    const double dax = (hi[0] * qw - qa * hi[6]) * z2 * densityX;
                    const double dbx = (hi[3] * qw - qb * hi[6]) * z2 * densityY;
                    const double day = (hi[1] * qw - qa * hi[7]) * z2 * densityX;
                    const double dby = (hi[4] * qw - qb * hi[7]) * z2 * densityY;
                    const double f2 = std::max(dax * dax + dbx * dbx, day * day + dby * dby);
                    if (f2 > 1.0) {
                        // log2 from the exponent plus a linear mantissa: close enough to blend levels.
                        int e = 0;
                        const double m = std::frexp(f2, &e); // f2 = m * 2^e, m in [0.5, 1)
                        lod = std::min(0.5 * (e - 1 + (2.0 * m - 1.0)), static_cast<double>(lastLevel));
                    }
                }
                if (lod <= 0.0) {
                    sample(0, a, b, s);
                } else {
                    const int l0 = static_cast<int>(lod);
                    const double t = lod - l0;
                    sample(l0, a, b, s);
                    if (t > 0.0 && l0 < lastLevel) {
                        double s1[4];
                        sample(l0 + 1, a, b, s1);
                        for (int k = 0; k < 4; ++k) {
                            s[k] += (s1[k] - s[k]) * t;
                        }
                    }
                }
                double s0 = s[0], s1 = s[1], s2 = s[2], s3 = s[3];
                s3 *= op;
                if (s3 <= 0.0) {
                    continue;
                }
                const double inv = 1.0 - s3;
                dst[0] = static_cast<std::uint8_t>(std::min(255.0, s0 * op + dst[0] * inv + 0.5));
                dst[1] = static_cast<std::uint8_t>(std::min(255.0, s1 * op + dst[1] * inv + 0.5));
                dst[2] = static_cast<std::uint8_t>(std::min(255.0, s2 * op + dst[2] * inv + 0.5));
                dst[3] = static_cast<std::uint8_t>(std::min(255.0, 255.0 * s3 + dst[3] * inv + 0.5));
                if (zrow && s3 >= kDepthWriteAlpha && z < zrow[x]) {
                    zrow[x] = static_cast<float>(z);
                }
            }
        }
    });
}

} // namespace

void compositeProjected(RgbaImage& canvas, const RgbaImage& picture, const Placement3D& placement, double offsetX,
                        double offsetY, double opacity, DepthBuffer* depthBuffer)
{
    if (canvas.empty() || picture.empty() || !(opacity > 0.0)) {
        return;
    }
    // Reduced copies for the parts shrunk on screen (mipmapping), only as
    // many as the most reduced part needs.
    const int depth = minificationLevel(placement, picture.width, picture.height, offsetX, offsetY);
    std::vector<RgbaImage> reduced;
    std::vector<const RgbaImage*> levels{&picture};
    for (int i = 0; i < depth && levels.back()->width > 1 && levels.back()->height > 1; ++i) {
        reduced.reserve(static_cast<std::size_t>(depth)); // keeps the addresses in `levels` valid
        reduced.push_back(halveImage(*levels.back()));
        levels.push_back(&reduced.back());
    }
    drawPlane(canvas, levels, picture.width, picture.height, placement, offsetX, offsetY, opacity, depthBuffer);
}

std::vector<std::size_t> compositeScene(RgbaImage& canvas, const std::vector<ScenePlane>& planes)
{
    std::vector<std::size_t> order(planes.size());
    std::vector<double> depth(planes.size());
    for (std::size_t i = 0; i < planes.size(); ++i) {
        order[i] = i;
        depth[i] = eyeDepth(planes[i].placement, planes[i].offsetX, planes[i].offsetY);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return depth[a] > depth[b]; });
    if (planes.size() == 1) {
        const ScenePlane& p = planes.front();
        if (p.picture) {
            compositeProjected(canvas, *p.picture, p.placement, p.offsetX, p.offsetY, p.opacity);
        }
        return order;
    }
    // One buffer per thread, reused from frame to frame (a 1080p buffer is
    // 8 MB: allocating it for every group of every frame is wasted work).
    thread_local DepthBuffer buffer(0, 0);
    const std::size_t size = static_cast<std::size_t>(canvas.width) * static_cast<std::size_t>(canvas.height);
    buffer.width = canvas.width;
    buffer.height = canvas.height;
    buffer.depth.assign(size, std::numeric_limits<float>::infinity());
    for (std::size_t i : order) {
        const ScenePlane& p = planes[i];
        if (p.picture) {
            compositeProjected(canvas, *p.picture, p.placement, p.offsetX, p.offsetY, p.opacity, &buffer);
        }
    }
    if (buffer.depth.capacity() > size * 2) {
        buffer.depth.shrink_to_fit(); // after a much larger export: give the memory back
    }
    return order;
}

} // namespace destiny::render
