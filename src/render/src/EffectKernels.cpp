#include "destiny/render/Effects.h"
#include "destiny/render/Parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace destiny::render {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxSide = 16384;

/// Rounds to nearest and clamps to 0..255 (no libm call: this is per pixel).
inline std::uint8_t clamp8(double v)
{
    if (!(v > 0.0)) {
        return 0; // also NaN
    }
    if (v >= 255.0) {
        return 255;
    }
    return static_cast<std::uint8_t>(v + 0.5);
}

std::size_t sz(int v)
{
    return static_cast<std::size_t>(v);
}

// ---- blur --------------------------------------------------------------------------

/// Radii of `n` box filters whose combination approximates a Gaussian with
/// the given sigma (W. Jarosz / I. Kutskir). More boxes: closer to a Gaussian.
std::vector<int> boxesForGauss(double sigma, int n)
{
    const double wIdeal = std::sqrt(12.0 * sigma * sigma / n + 1.0);
    int wl = static_cast<int>(std::floor(wIdeal));
    if (wl % 2 == 0) {
        --wl;
    }
    const int wu = wl + 2;
    const double mIdeal = (12.0 * sigma * sigma - n * wl * wl - 4.0 * n * wl - 3.0 * n) / (-4.0 * wl - 4.0);
    const int m = static_cast<int>(std::lround(mIdeal));
    std::vector<int> r(sz(n));
    for (int i = 0; i < n; ++i) {
        r[sz(i)] = ((i < m ? wl : wu) - 1) / 2;
    }
    return r;
}

int sum(const std::vector<int>& v)
{
    int s = 0;
    for (int x : v) {
        s += x;
    }
    return s;
}

/// Premultiplied float planes: colour = c * a, alpha = a * 255 (0..65025).
/// Float keeps the running sums vectorizable; the error of the sliding sums
/// stays far below one 8-bit step.
struct PremulBuffer {
    int width = 0;
    int height = 0;
    std::vector<float> v; // 4 per pixel

    float* at(int x, int y) { return v.data() + (sz(y) * sz(width) + sz(x)) * 4; }
};

PremulBuffer toPremul(const RgbaImage& img, int padX, int padY)
{
    PremulBuffer b;
    b.width = img.width + 2 * padX;
    b.height = img.height + 2 * padY;
    b.v.assign(sz(b.width) * sz(b.height) * 4, 0.0f);
    parallelFor(img.height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* s = img.pixel(0, y);
            float* d = b.at(padX, y + padY);
            for (int x = 0; x < img.width; ++x, s += 4, d += 4) {
                const float a = s[3];
                d[0] = s[0] * a;
                d[1] = s[1] * a;
                d[2] = s[2] * a;
                d[3] = a * 255.0f;
            }
        }
    });
    return b;
}

RgbaImage fromPremul(PremulBuffer& b)
{
    RgbaImage out(b.width, b.height, 0, 0, 0, 0);
    parallelFor(b.height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* s = b.at(0, y);
            std::uint8_t* d = out.pixel(0, y);
            for (int x = 0; x < b.width; ++x, s += 4, d += 4) {
                const float A = s[3];
                if (A < 127.5f) { // alpha rounds to 0
                    continue;
                }
                d[3] = clamp8(A / 255.0f);
                const float k = 255.0f / A;
                d[0] = clamp8(s[0] * k);
                d[1] = clamp8(s[1] * k);
                d[2] = clamp8(s[2] * k);
            }
        }
    });
    return out;
}

/// One box pass over `count` 4-channel samples (contiguous) from `src` into
/// `dst` (O(count)). clampEdges: samples outside repeat the edge; otherwise zero.
void boxLine(const float* src, float* dst, int count, int r, bool clampEdges)
{
    static const float zero[4] = {0, 0, 0, 0};
    auto px = [&](int i) -> const float* {
        if (i < 0 || i >= count) {
            if (!clampEdges) {
                return zero;
            }
            i = i < 0 ? 0 : count - 1;
        }
        return src + sz(i) * 4;
    };
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0; // double: long lines, wide windows
    for (int i = -r; i <= r; ++i) {
        const float* p = px(i);
        s0 += p[0];
        s1 += p[1];
        s2 += p[2];
        s3 += p[3];
    }
    for (int i = 0; i < count; ++i) {
        float* d = dst + sz(i) * 4;
        d[0] = static_cast<float>(s0) * inv;
        d[1] = static_cast<float>(s1) * inv;
        d[2] = static_cast<float>(s2) * inv;
        d[3] = static_cast<float>(s3) * inv;
        const bool inside = i - r >= 0 && i + r + 1 < count;
        const float* add = inside ? src + sz(i + r + 1) * 4 : px(i + r + 1);
        const float* rem = inside ? src + sz(i - r) * 4 : px(i - r);
        s0 += add[0] - rem[0];
        s1 += add[1] - rem[1];
        s2 += add[2] - rem[2];
        s3 += add[3] - rem[3];
    }
}

/// Vertical box pass over a strip stored row-major with `stride` floats per
/// row (`lanes` floats used), using running sums per lane (vectorizes).
void boxStrip(const float* src, float* dst, int rows, std::size_t lanes, std::size_t stride, int r, bool clampEdges,
              std::vector<float>& sums)
{
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    sums.assign(lanes, 0.0f);
    float* sm = sums.data();
    auto rowAt = [&](int y) -> const float* {
        if (y < 0 || y >= rows) {
            if (!clampEdges) {
                return nullptr;
            }
            y = y < 0 ? 0 : rows - 1;
        }
        return src + sz(y) * stride;
    };
    for (int k = -r; k <= r; ++k) {
        if (const float* row = rowAt(k)) {
            for (std::size_t i = 0; i < lanes; ++i) {
                sm[i] += row[i];
            }
        }
    }
    for (int y = 0; y < rows; ++y) {
        float* d = dst + sz(y) * stride;
        for (std::size_t i = 0; i < lanes; ++i) {
            d[i] = sm[i] * inv;
        }
        const float* add = rowAt(y + r + 1);
        const float* rem = rowAt(y - r);
        if (add) {
            for (std::size_t i = 0; i < lanes; ++i) {
                sm[i] += add[i];
            }
        }
        if (rem) {
            for (std::size_t i = 0; i < lanes; ++i) {
                sm[i] -= rem[i];
            }
        }
    }
}

/// Three box passes per axis. All passes of an axis run while the data is in
/// cache: per row horizontally, per narrow column strip vertically.
void blurPremul(PremulBuffer& b, const std::vector<int>& rx, const std::vector<int>& ry, bool clampEdges)
{
    const int w = b.width;
    const int h = b.height;
    if (sum(rx) > 0) {
        parallelFor(h, 16, [&](int y0, int y1) {
            std::vector<float> a(sz(w) * 4);
            std::vector<float> c(sz(w) * 4);
            for (int y = y0; y < y1; ++y) {
                float* row = b.at(0, y);
                const float* cur = row;
                float* bufs[2] = {a.data(), c.data()};
                int which = 0;
                for (int r : rx) {
                    if (r > 0) {
                        boxLine(cur, bufs[which], w, r, clampEdges);
                        cur = bufs[which];
                        which ^= 1;
                    }
                }
                if (cur != row) {
                    std::memcpy(row, cur, sz(w) * 4 * sizeof(float));
                }
            }
        });
    }
    if (sum(ry) > 0) {
        constexpr int kStrip = 32; // pixels per strip: 32 x 4 floats per row
        const int strips = (w + kStrip - 1) / kStrip;
        parallelFor(strips, 1, [&](int s0, int s1) {
        std::vector<float> a;
        std::vector<float> c;
        std::vector<float> sums;
        for (int x0 = s0 * kStrip; x0 < std::min(w, s1 * kStrip); x0 += kStrip) {
            const int sw = std::min(kStrip, w - x0);
            const std::size_t lanes = sz(sw) * 4;
            a.resize(lanes * sz(h));
            c.resize(lanes * sz(h));
            for (int y = 0; y < h; ++y) {
                std::memcpy(&a[sz(y) * lanes], b.at(x0, y), lanes * sizeof(float));
            }
            float* cur = a.data();
            float* other = c.data();
            for (int r : ry) {
                if (r > 0) {
                    boxStrip(cur, other, h, lanes, lanes, r, clampEdges, sums);
                    std::swap(cur, other);
                }
            }
            for (int y = 0; y < h; ++y) {
                std::memcpy(b.at(x0, y), cur + sz(y) * lanes, lanes * sizeof(float));
            }
        }
        });
    }
}

std::vector<int> boxesForRadius(double radius, int passes)
{
    // "Radius" = visible reach of the blur, about two standard deviations.
    if (!(radius >= 0.5)) {
        return std::vector<int>(sz(passes), 0);
    }
    return boxesForGauss(std::min(radius, static_cast<double>(kMaxSide)) / 2.0, passes);
}

} // namespace

// ---- building blocks ------------------------------------------------------------------

bool ColorAdjust::isIdentity() const noexcept
{
    return brightness == 0.0 && contrast == 0.0 && saturation == 100.0 && gamma == 1.0 && hue == 0.0 &&
           gain[0] == 1.0 && gain[1] == 1.0 && gain[2] == 1.0;
}

std::array<double, 3> whiteBalanceGains(double temperature, double tint) noexcept
{
    const double t = std::clamp(temperature, -100.0, 100.0) / 100.0;
    const double n = std::clamp(tint, -100.0, 100.0) / 100.0;
    if (t == 0.0 && n == 0.0) {
        return {1.0, 1.0, 1.0};
    }
    std::array<double, 3> g{1.0 + 0.3 * t, 1.0, 1.0 - 0.3 * t};
    g[0] *= 1.0 + 0.15 * n;
    g[1] *= 1.0 - 0.3 * n;
    g[2] *= 1.0 + 0.15 * n;
    const double y = luma709(g[0], g[1], g[2]);
    for (double& v : g) {
        v /= y;
    }
    return g;
}

void mixWithOriginal(RgbaImage& img, const RgbaImage& original, double amount)
{
    const double k = std::clamp(amount, 0.0, 1.0);
    if (k <= 0.0 || img.width != original.width || img.height != original.height) {
        return;
    }
    if (k >= 1.0) {
        img.pixels = original.pixels;
        return;
    }
    const auto pixelCount = static_cast<int>(img.pixels.size() / 4);
    parallelFor(pixelCount, 16384, [&](int p0, int p1) {
        for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
            std::uint8_t* d = &img.pixels[i];
            const std::uint8_t* o = &original.pixels[i];
            const double ad = d[3] / 255.0;
            const double ao = o[3] / 255.0;
            const double a = ad + (ao - ad) * k;
            if (a <= 0.0) {
                d[0] = d[1] = d[2] = d[3] = 0;
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                const double pd = d[c] * ad;
                const double po = o[c] * ao;
                d[c] = clamp8((pd + (po - pd) * k) / a);
            }
            d[3] = clamp8(a * 255.0);
        }
    });
}

ColorAdjustTables prepareColorAdjust(const ColorAdjust& a)
{
    ColorAdjustTables t;
    // Per-channel curve: brightness, then contrast around mid grey, then gamma.
    std::array<double, 256> curve{};
    const double c = std::clamp(a.contrast, -100.0, 100.0) / 100.0;
    const double k = c >= 0 ? 1.0 / std::max(0.01, 1.0 - c * 0.99) : 1.0 + c;
    const double g = std::max(0.01, a.gamma);
    for (int i = 0; i < 256; ++i) {
        double v = i / 255.0;
        v += std::clamp(a.brightness, -100.0, 100.0) / 200.0;
        v = (v - 0.5) * k + 0.5;
        v = std::clamp(v, 0.0, 1.0);
        v = std::pow(v, 1.0 / g);
        curve[sz(i)] = v * 255.0;
    }
    // Channel gains after the curve: one curve (and table) per channel.
    auto& curves = t.curves;
    auto& lut = t.lut;
    bool curveIsIdentity = true;
    for (std::size_t ch = 0; ch < 3; ++ch) {
        const double gain = std::max(0.0, a.gain[ch]);
        for (int i = 0; i < 256; ++i) {
            curves[ch][sz(i)] = std::clamp(curve[sz(i)] * gain, 0.0, 255.0);
            lut[ch][sz(i)] = clamp8(curves[ch][sz(i)]);
            curveIsIdentity = curveIsIdentity && lut[ch][sz(i)] == i;
        }
    }

    // Saturation and hue as one luminance-preserving 3x3 matrix.
    const double s = std::max(0.0, a.saturation / 100.0);
    const double rad = a.hue * kPi / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double hueM[3][3] = {
        {0.213 + cs * 0.787 - sn * 0.213, 0.715 - cs * 0.715 - sn * 0.715, 0.072 - cs * 0.072 + sn * 0.928},
        {0.213 - cs * 0.213 + sn * 0.143, 0.715 + cs * 0.285 + sn * 0.140, 0.072 - cs * 0.072 - sn * 0.283},
        {0.213 - cs * 0.213 - sn * 0.787, 0.715 - cs * 0.715 + sn * 0.715, 0.072 + cs * 0.928 + sn * 0.072}};
    const double satM[3][3] = {{0.213 + 0.787 * s, 0.715 - 0.715 * s, 0.072 - 0.072 * s},
                               {0.213 - 0.213 * s, 0.715 + 0.285 * s, 0.072 - 0.072 * s},
                               {0.213 - 0.213 * s, 0.715 - 0.715 * s, 0.072 + 0.928 * s}};
    for (int r = 0; r < 3; ++r) {
        for (int col = 0; col < 3; ++col) {
            t.m[sz(r)][sz(col)] = satM[r][0] * hueM[0][col] + satM[r][1] * hueM[1][col] + satM[r][2] * hueM[2][col];
        }
    }
    t.matrixIsIdentity = std::abs(s - 1.0) < 1e-12 && std::abs(a.hue) < 1e-12;
    t.curveIsIdentity = curveIsIdentity;
    return t;
}

void adjustColor(RgbaImage& img, const ColorAdjust& a)
{
    if (a.isIdentity()) {
        return;
    }
    const ColorAdjustTables t = prepareColorAdjust(a);
    const auto& curves = t.curves;
    const auto& lut = t.lut;
    const auto& m = t.m;
    const bool matrixIsIdentity = t.matrixIsIdentity;
    if (t.curveIsIdentity && matrixIsIdentity) {
        return;
    }
    const auto pixelCount = static_cast<int>(img.pixels.size() / 4);
    parallelFor(pixelCount, 16384, [&](int p0, int p1) {
    for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
        std::uint8_t* p = &img.pixels[i];
        if (p[3] == 0) {
            continue;
        }
        if (matrixIsIdentity) {
            p[0] = lut[0][p[0]];
            p[1] = lut[1][p[1]];
            p[2] = lut[2][p[2]];
            continue;
        }
        const double r = curves[0][p[0]];
        const double gg = curves[1][p[1]];
        const double b = curves[2][p[2]];
        p[0] = clamp8(m[0][0] * r + m[0][1] * gg + m[0][2] * b);
        p[1] = clamp8(m[1][0] * r + m[1][1] * gg + m[1][2] * b);
        p[2] = clamp8(m[2][0] * r + m[2][1] * gg + m[2][2] * b);
    }
    });
}

std::vector<int> boxRadiiForBlur(double radius, int passes)
{
    return boxesForRadius(radius, std::clamp(passes, 1, 6));
}

void blurImage(RgbaImage& img, double radiusX, double radiusY, bool expand, int* padXOut, int* padYOut, int passes)
{
    passes = std::clamp(passes, 1, 6);
    const auto rx = boxesForRadius(radiusX, passes);
    const auto ry = boxesForRadius(radiusY, passes);
    int padX = 0;
    int padY = 0;
    if (expand) {
        padX = sum(rx);
        padY = sum(ry);
    }
    if (padXOut) {
        *padXOut = padX;
    }
    if (padYOut) {
        *padYOut = padY;
    }
    if (img.empty() || (padX == 0 && padY == 0 && sum(rx) == 0 && sum(ry) == 0)) {
        return;
    }
    if (img.width + 2 * padX > kMaxSide || img.height + 2 * padY > kMaxSide) {
        return;
    }
    PremulBuffer b = toPremul(img, padX, padY);
    blurPremul(b, rx, ry, !expand);
    img = fromPremul(b);
}

void sharpenImage(RgbaImage& img, double amount, double radiusX, double radiusY, double threshold)
{
    if (img.empty() || amount <= 0.0) {
        return;
    }
    RgbaImage blurred = img;
    blurImage(blurred, radiusX, radiusY, false);
    parallelFor(static_cast<int>(img.pixels.size() / 4), 16384, [&](int p0, int p1) {
        for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
            if (threshold > 0.0) {
                // Only edges: skip where the local contrast is below the threshold (noise, skin).
                const double d = std::abs(luma709(img.pixels[i], img.pixels[i + 1], img.pixels[i + 2]) -
                                          luma709(blurred.pixels[i], blurred.pixels[i + 1], blurred.pixels[i + 2]));
                if (d < threshold) {
                    continue;
                }
            }
            for (std::size_t c = 0; c < 3; ++c) {
                const double v = img.pixels[i + c];
                img.pixels[i + c] = clamp8(v + amount * (v - blurred.pixels[i + c]));
            }
        }
    });
}

RgbaImage resampleAffine(const RgbaImage& src, int outWidth, int outHeight, double a, double b, double c, double d,
                         double e, double f, bool nearest)
{
    RgbaImage out(std::max(1, outWidth), std::max(1, outHeight), 0, 0, 0, 0);
    if (src.empty()) {
        return out;
    }
    if (nearest) {
        // Pixel art / dot look: each output pixel copies the source pixel it falls in.
        parallelFor(out.height, 16, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                std::uint8_t* dst = out.pixel(0, y);
                const double py = y + 0.5;
                double u = a * 0.5 + b * py + c;
                double v = d * 0.5 + e * py + f;
                for (int x = 0; x < out.width; ++x, dst += 4, u += a, v += d) {
                    const double fu = std::floor(u);
                    const double fv = std::floor(v);
                    if (fu < 0 || fv < 0 || fu >= src.width || fv >= src.height) {
                        continue;
                    }
                    const std::uint8_t* s = src.pixel(static_cast<int>(fu), static_cast<int>(fv));
                    std::copy(s, s + 4, dst);
                }
            }
        });
        return out;
    }
    // Premultiplied float copy with a one pixel transparent border, so the
    // inner loop needs no bounds checks.
    const int pw = src.width + 2;
    const int ph = src.height + 2;
    std::vector<float> pm(sz(pw) * sz(ph) * 4, 0.0f);
    parallelFor(src.height, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
        const std::uint8_t* s = src.pixel(0, y);
        float* t = &pm[(sz(y + 1) * sz(pw) + 1) * 4];
        for (int x = 0; x < src.width; ++x, s += 4, t += 4) {
            const float al = s[3];
            t[0] = s[0] * al;
            t[1] = s[1] * al;
            t[2] = s[2] * al;
            t[3] = al;
        }
    }
    });
    parallelFor(out.height, 16, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
        std::uint8_t* dst = out.pixel(0, y);
        const double py = y + 0.5;
        // Source position of the first pixel centre in this row, then per-pixel steps.
        double u = a * 0.5 + b * py + c - 0.5;
        double v = d * 0.5 + e * py + f - 0.5;
        for (int x = 0; x < out.width; ++x, dst += 4, u += a, v += d) {
            if (u <= -1.0 || v <= -1.0 || u >= src.width || v >= src.height) {
                continue;
            }
            const double fu = std::floor(u);
            const double fv = std::floor(v);
            const int ix = static_cast<int>(fu) + 1; // +1: border
            const int iy = static_cast<int>(fv) + 1;
            const float fx = static_cast<float>(u - fu);
            const float fy = static_cast<float>(v - fv);
            const float* p00 = &pm[(sz(iy) * sz(pw) + sz(ix)) * 4];
            const float* p10 = p00 + 4;
            const float* p01 = p00 + sz(pw) * 4;
            const float* p11 = p01 + 4;
            const float w00 = (1 - fx) * (1 - fy);
            const float w10 = fx * (1 - fy);
            const float w01 = (1 - fx) * fy;
            const float w11 = fx * fy;
            const float al = p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11;
            if (al < 0.5f) {
                continue;
            }
            const float k = 1.0f / al;
            for (int ch = 0; ch < 3; ++ch) {
                dst[ch] = clamp8((p00[ch] * w00 + p10[ch] * w10 + p01[ch] * w01 + p11[ch] * w11) * k);
            }
            dst[3] = clamp8(al);
        }
    }
    });
    return out;
}

} // namespace destiny::render
