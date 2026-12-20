#include "WarpCommon.h"

#include "BlurKernels.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace destiny::render::builtin {

void meshWarp(EffectedImage& img, int cells, const std::function<Vec2(double u, double v)>& forward)
{
    const int w = img.image.width;
    const int h = img.image.height;
    if (w <= 0 || h <= 0) {
        return;
    }
    cells = std::clamp(cells, 1, 256);
    // The grid reaches 1.5 source pixels beyond the picture so that its edge
    // fades out smoothly (the bilinear sample there is transparent).
    const double eu = 1.5 / w;
    const double ev = 1.5 / h;
    const int n = cells + 1;
    std::vector<Vec2> src(sz(n * n));
    std::vector<Vec2> dst(sz(n * n));
    double minX = std::numeric_limits<double>::max(), minY = minX;
    double maxX = std::numeric_limits<double>::lowest(), maxY = maxX;
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const double u = -eu + (1 + 2 * eu) * i / cells;
            const double v = -ev + (1 + 2 * ev) * j / cells;
            const Vec2 d = forward(u, v);
            if (!std::isfinite(d.x) || !std::isfinite(d.y)) {
                return;
            }
            src[sz(j * n + i)] = {u * w, v * h};
            dst[sz(j * n + i)] = d;
            minX = std::min(minX, d.x);
            minY = std::min(minY, d.y);
            maxX = std::max(maxX, d.x);
            maxY = std::max(maxY, d.y);
        }
    }
    const double x0 = std::floor(minX);
    const double y0 = std::floor(minY);
    const double outW = std::ceil(maxX) - x0;
    const double outH = std::ceil(maxY) - y0;
    if (outW < 1 || outH < 1 || outW > kMaxSide || outH > kMaxSide) {
        return;
    }
    const int W = static_cast<int>(outW);
    const int H = static_cast<int>(outH);
    const PremulImage in = PremulImage::from(img.image);
    PremulImage out;
    out.width = W;
    out.height = H;
    out.v.assign(sz(W) * sz(H) * 4, 0.0f);

    struct Tri {
        Vec2 d[3];
        Vec2 s[3];
        double minY, maxY;
    };
    std::vector<Tri> tris;
    tris.reserve(sz(cells * cells * 2));
    auto addTri = [&](int a, int b, int c) {
        Tri t{};
        const int idx[3] = {a, b, c};
        for (int k = 0; k < 3; ++k) {
            t.d[k] = {dst[sz(idx[k])].x - x0, dst[sz(idx[k])].y - y0};
            t.s[k] = src[sz(idx[k])];
        }
        t.minY = std::min({t.d[0].y, t.d[1].y, t.d[2].y});
        t.maxY = std::max({t.d[0].y, t.d[1].y, t.d[2].y});
        tris.push_back(t);
    };
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            const int a = j * n + i, b = a + 1, c = a + n, d = c + 1;
            addTri(a, b, d);
            addTri(a, d, c);
        }
    }
    // Rows in bands, each band visiting every triangle in the same order:
    // deterministic, and no two threads write the same pixel.
    parallelFor(H, 8, [&](int r0, int r1) {
        for (const Tri& t : tris) {
            if (t.maxY < r0 || t.minY > r1) {
                continue;
            }
            const double ax = t.d[0].x, ay = t.d[0].y;
            const double e1x = t.d[1].x - ax, e1y = t.d[1].y - ay;
            const double e2x = t.d[2].x - ax, e2y = t.d[2].y - ay;
            const double det = e1x * e2y - e2x * e1y;
            if (std::abs(det) < 1e-12) {
                continue;
            }
            const int ys = std::max(r0, static_cast<int>(std::floor(t.minY)));
            const int ye = std::min(r1 - 1, static_cast<int>(std::ceil(t.maxY)));
            const double triMinX = std::min({t.d[0].x, t.d[1].x, t.d[2].x});
            const double triMaxX = std::max({t.d[0].x, t.d[1].x, t.d[2].x});
            const int xs = std::max(0, static_cast<int>(std::floor(triMinX)));
            const int xe = std::min(W - 1, static_cast<int>(std::ceil(triMaxX)));
            constexpr double kEps = -1e-7;
            for (int y = ys; y <= ye; ++y) {
                const double py = y + 0.5 - ay;
                for (int x = xs; x <= xe; ++x) {
                    const double px = x + 0.5 - ax;
                    const double b1 = (px * e2y - e2x * py) / det;
                    const double b2 = (e1x * py - px * e1y) / det;
                    const double b0 = 1 - b1 - b2;
                    if (b0 < kEps || b1 < kEps || b2 < kEps) {
                        continue;
                    }
                    const double sx = b0 * t.s[0].x + b1 * t.s[1].x + b2 * t.s[2].x;
                    const double sy = b0 * t.s[0].y + b1 * t.s[1].y + b2 * t.s[2].y;
                    float s[4];
                    in.sample(sx, sy, false, s);
                    float* o = out.at(x, y);
                    o[0] = s[0];
                    o[1] = s[1];
                    o[2] = s[2];
                    o[3] = s[3];
                }
            }
        }
    });
    img.image = out.toRgba();
    img.offsetX += x0 + W / 2.0 - w / 2.0;
    img.offsetY += y0 + H / 2.0 - h / 2.0;
}

namespace {

std::uint64_t mix64(std::uint64_t h) noexcept
{
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return h;
}

std::uint64_t lattice(std::uint64_t seed, std::int64_t x, std::int64_t y, std::int64_t z) noexcept
{
    std::uint64_t h = seed * 0x9E3779B97F4A7C15ull;
    h = mix64(h ^ static_cast<std::uint64_t>(x) * 0x8CB92BA72F3D8DD7ull);
    h = mix64(h ^ static_cast<std::uint64_t>(y) * 0xD6E8FEB86659FD93ull);
    h = mix64(h ^ static_cast<std::uint64_t>(z) * 0xA0761D6478BD642Full);
    return h;
}

double grad(std::uint64_t h, double x, double y, double z) noexcept
{
    // The 12 edge directions of a cube (Perlin's improved noise).
    switch (h % 12) {
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    default: return -y - z;
    }
}

double fade(double t) noexcept
{
    return t * t * t * (t * (t * 6 - 15) + 10);
}

double lerp(double a, double b, double t) noexcept
{
    return a + (b - a) * t;
}

} // namespace

double gradientNoise3(double x, double y, double z, std::uint64_t seed) noexcept
{
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    const double dx = x - fx, dy = y - fy, dz = z - fz;
    const double u = fade(dx), v = fade(dy), w = fade(dz);
    auto g = [&](int a, int b, int c) {
        return grad(lattice(seed, ix + a, iy + b, iz + c), dx - a, dy - b, dz - c);
    };
    const double x00 = lerp(g(0, 0, 0), g(1, 0, 0), u);
    const double x10 = lerp(g(0, 1, 0), g(1, 1, 0), u);
    const double x01 = lerp(g(0, 0, 1), g(1, 0, 1), u);
    const double x11 = lerp(g(0, 1, 1), g(1, 1, 1), u);
    return std::clamp(lerp(lerp(x00, x10, v), lerp(x01, x11, v), w), -1.0, 1.0);
}

double valueNoise3(double x, double y, double z, std::uint64_t seed, bool interpolate) noexcept
{
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    auto val = [&](int a, int b, int c) {
        return static_cast<double>(lattice(seed, ix + a, iy + b, iz + c) >> 11) / 4503599627370496.0 - 1.0;
    };
    // Time (z) always blends smoothly, so evolution never jumps.
    const double w = fade(z - fz);
    if (!interpolate) {
        return lerp(val(0, 0, 0), val(0, 0, 1), w);
    }
    const double u = x - fx; // 線形: straight lines between lattice values
    const double v = y - fy;
    const double a0 = lerp(lerp(val(0, 0, 0), val(1, 0, 0), u), lerp(val(0, 1, 0), val(1, 1, 0), u), v);
    const double a1 = lerp(lerp(val(0, 0, 1), val(1, 0, 1), u), lerp(val(0, 1, 1), val(1, 1, 1), u), v);
    return lerp(a0, a1, w);
}

double fbm3(double x, double y, double z, double octaves, double lacunarity, double gain, std::uint64_t seed) noexcept
{
    octaves = std::clamp(octaves, 1.0, 20.0);
    double sum = 0, amp = 1, norm = 0;
    const int full = static_cast<int>(std::floor(octaves));
    const double frac = octaves - full;
    for (int o = 0; o < full + (frac > 1e-6 ? 1 : 0); ++o) {
        const double weight = o < full ? 1.0 : frac;
        sum += weight * amp * gradientNoise3(x, y, z, seed + static_cast<std::uint64_t>(o) * std::uint64_t{0x632BE5AB});
        norm += weight * amp;
        amp *= gain;
        x *= lacunarity;
        y *= lacunarity;
        z *= 1.3; // finer detail also evolves a little faster
    }
    return norm > 0 ? std::clamp(sum / norm * 1.6, -1.0, 1.0) : 0.0;
}

} // namespace destiny::render::builtin
