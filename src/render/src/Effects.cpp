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

/// Radii of three box filters whose combination approximates a Gaussian with
/// the given sigma (W. Jarosz / I. Kutskir).
std::array<int, 3> boxesForGauss(double sigma)
{
    const int n = 3;
    const double wIdeal = std::sqrt(12.0 * sigma * sigma / n + 1.0);
    int wl = static_cast<int>(std::floor(wIdeal));
    if (wl % 2 == 0) {
        --wl;
    }
    const int wu = wl + 2;
    const double mIdeal = (12.0 * sigma * sigma - n * wl * wl - 4.0 * n * wl - 3.0 * n) / (-4.0 * wl - 4.0);
    const int m = static_cast<int>(std::lround(mIdeal));
    std::array<int, 3> r{};
    for (int i = 0; i < n; ++i) {
        r[sz(i)] = ((i < m ? wl : wu) - 1) / 2;
    }
    return r;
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
void blurPremul(PremulBuffer& b, const std::array<int, 3>& rx, const std::array<int, 3>& ry, bool clampEdges)
{
    const int w = b.width;
    const int h = b.height;
    if (rx[0] + rx[1] + rx[2] > 0) {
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
    if (ry[0] + ry[1] + ry[2] > 0) {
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

std::array<int, 3> boxesForRadius(double radius)
{
    // "Radius" = visible reach of the blur, about two standard deviations.
    if (!(radius >= 0.5)) {
        return {0, 0, 0};
    }
    return boxesForGauss(std::min(radius, static_cast<double>(kMaxSide)) / 2.0);
}

// ---- built-in effects --------------------------------------------------------------

void colorEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    ColorAdjust a;
    a.brightness = e.value("brightness", 0);
    a.contrast = e.value("contrast", 0);
    a.saturation = e.value("saturation", 100);
    a.gamma = e.value("gamma", 1);
    a.hue = e.value("hue", 0);
    adjustColor(img.image, a);
}

void blurEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 0);
    const bool fixed = e.value("fixedSize", 0) >= 0.5;
    int padX = 0;
    int padY = 0;
    blurImage(img.image, r * ctx.scaleX, r * ctx.scaleY, !fixed, &padX, &padY);
    (void)padX; // growing on both sides keeps the centre where it was
    (void)padY;
}

void sharpenEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double r = e.value("radius", 2);
    sharpenImage(img.image, e.value("amount", 100) / 100.0, r * ctx.scaleX, r * ctx.scaleY);
}

void cropEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    RgbaImage& src = img.image;
    const int top = static_cast<int>(std::lround(e.value("top", 0) * ctx.scaleY));
    const int bottom = static_cast<int>(std::lround(e.value("bottom", 0) * ctx.scaleY));
    const int left = static_cast<int>(std::lround(e.value("left", 0) * ctx.scaleX));
    const int right = static_cast<int>(std::lround(e.value("right", 0) * ctx.scaleX));
    if (top == 0 && bottom == 0 && left == 0 && right == 0) {
        return;
    }
    const int w = src.width - left - right;
    const int h = src.height - top - bottom;
    img.offsetX += (left - right) / 2.0;
    img.offsetY += (top - bottom) / 2.0;
    if (w <= 0 || h <= 0) {
        img.image = RgbaImage();
        return;
    }
    RgbaImage out(w, h, 0, 0, 0, 0);
    for (int y = 0; y < h; ++y) {
        std::memcpy(out.pixel(0, y), src.pixel(left, y + top), sz(w) * 4);
    }
    img.image = std::move(out);
}

void scaleEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const double base = e.value("scale", 100) / 100.0;
    const double sx = base * e.value("scaleX", 100) / 100.0;
    const double sy = base * e.value("scaleY", 100) / 100.0;
    if (std::abs(sx - 1.0) < 1e-12 && std::abs(sy - 1.0) < 1e-12) {
        return;
    }
    img.offsetX *= sx;
    img.offsetY *= sy;
    const double fw = img.image.width * sx;
    const double fh = img.image.height * sy;
    if (fw < 0.5 || fh < 0.5) {
        img.image = RgbaImage();
        return;
    }
    const int w = static_cast<int>(std::lround(fw));
    const int h = static_cast<int>(std::lround(fh));
    if (w > kMaxSide || h > kMaxSide) {
        return; // refuse absurd sizes rather than exhausting memory
    }
    img.image = resampleAffine(img.image, w, h, static_cast<double>(img.image.width) / w, 0, 0, 0,
                               static_cast<double>(img.image.height) / h, 0);
}

void rotateEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    // Rotation is clockwise on screen. Object pixels are not square when the
    // object is stretched, so rotate in object space: undo the stretch, rotate, redo.
    double deg = std::fmod(e.value("angle", 0), 360.0);
    if (std::abs(deg) < 1e-9) {
        return;
    }
    const double rad = deg * kPi / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double kx = ctx.scaleX > 0 ? ctx.scaleX : 1.0;
    const double ky = ctx.scaleY > 0 ? ctx.scaleY : 1.0;
    // Forward map in image pixels: M = S * R * S^-1 with S = diag(kx, ky).
    const double m00 = cs;
    const double m01 = -sn * kx / ky;
    const double m10 = sn * ky / kx;
    const double m11 = cs;
    const double ox = img.offsetX;
    const double oy = img.offsetY;
    img.offsetX = m00 * ox + m01 * oy;
    img.offsetY = m10 * ox + m11 * oy;

    const double W = img.image.width;
    const double H = img.image.height;
    const double bw = std::abs(m00) * W + std::abs(m01) * H;
    const double bh = std::abs(m10) * W + std::abs(m11) * H;
    const int ow = std::max(1, static_cast<int>(std::ceil(bw - 1e-6)));
    const int oh = std::max(1, static_cast<int>(std::ceil(bh - 1e-6)));
    if (ow > kMaxSide || oh > kMaxSide) {
        return;
    }
    // Inverse of M (det = cs^2 + sn^2 = 1).
    const double i00 = m11;
    const double i01 = -m01;
    const double i10 = -m10;
    const double i11 = m00;
    const double cx = ow / 2.0;
    const double cy = oh / 2.0;
    img.image = resampleAffine(img.image, ow, oh, i00, i01, -i00 * cx - i01 * cy + W / 2.0, i10, i11,
                               -i10 * cx - i11 * cy + H / 2.0);
}

void fadeEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double in = e.value("fadeIn", 0);
    const double out = e.value("fadeOut", 0);
    double f = 1.0;
    if (in > 0) {
        f = std::min(f, std::clamp(ctx.localSeconds / in, 0.0, 1.0));
    }
    if (out > 0) {
        f = std::min(f, std::clamp(ctx.remainingSeconds / out, 0.0, 1.0));
    }
    if (f >= 1.0) {
        return;
    }
    const int k = static_cast<int>(std::lround(f * 256.0));
    for (std::size_t i = 3; i < img.image.pixels.size(); i += 4) {
        img.image.pixels[i] = static_cast<std::uint8_t>((img.image.pixels[i] * k + 128) >> 8);
    }
}

struct Entry {
    const char* type;
    VideoEffectFn fn;
};

constexpr Entry kVideoEffects[] = {
    {model::effect_type::kColor, &colorEffect},   {model::effect_type::kBlur, &blurEffect},
    {model::effect_type::kSharpen, &sharpenEffect}, {model::effect_type::kCrop, &cropEffect},
    {model::effect_type::kScale, &scaleEffect},   {model::effect_type::kRotate, &rotateEffect},
    {model::effect_type::kFade, &fadeEffect},
};

} // namespace

VideoEffectFn findVideoEffect(std::string_view type)
{
    for (const auto& e : kVideoEffects) {
        if (type == e.type) {
            return e.fn;
        }
    }
    return nullptr;
}

void applyVideoEffects(EffectedImage& img, const std::vector<model::Effect>& effects, const EffectContext& ctx,
                       int* skipped)
{
    for (const auto& e : effects) {
        if (!e.enabled) {
            continue;
        }
        const model::EffectInfo* info = model::findEffectInfo(e.type);
        if (info && info->target == model::EffectTarget::Audio) {
            continue;
        }
        const VideoEffectFn fn = findVideoEffect(e.type);
        if (!fn) {
            if (skipped) {
                ++*skipped;
            }
            continue;
        }
        if (img.image.empty()) {
            continue;
        }
        fn(img, e, ctx);
    }
}

double audioEffectGain(const std::vector<model::Effect>& effects)
{
    double gain = 1.0;
    for (const auto& e : effects) {
        if (e.enabled && e.type == model::effect_type::kVolume) {
            gain *= std::clamp(e.value("gain", 100), 0.0, 400.0) / 100.0;
        }
    }
    return gain;
}

// ---- building blocks ------------------------------------------------------------------

void adjustColor(RgbaImage& img, const ColorAdjust& a)
{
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
    std::array<std::uint8_t, 256> lut{};
    bool curveIsIdentity = true;
    for (int i = 0; i < 256; ++i) {
        lut[sz(i)] = clamp8(curve[sz(i)]);
        curveIsIdentity = curveIsIdentity && lut[sz(i)] == i;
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
    double m[3][3];
    for (int r = 0; r < 3; ++r) {
        for (int col = 0; col < 3; ++col) {
            m[r][col] = satM[r][0] * hueM[0][col] + satM[r][1] * hueM[1][col] + satM[r][2] * hueM[2][col];
        }
    }
    const bool matrixIsIdentity = std::abs(s - 1.0) < 1e-12 && std::abs(a.hue) < 1e-12;
    if (curveIsIdentity && matrixIsIdentity) {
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
            p[0] = lut[p[0]];
            p[1] = lut[p[1]];
            p[2] = lut[p[2]];
            continue;
        }
        const double r = curve[p[0]];
        const double gg = curve[p[1]];
        const double b = curve[p[2]];
        p[0] = clamp8(m[0][0] * r + m[0][1] * gg + m[0][2] * b);
        p[1] = clamp8(m[1][0] * r + m[1][1] * gg + m[1][2] * b);
        p[2] = clamp8(m[2][0] * r + m[2][1] * gg + m[2][2] * b);
    }
    });
}

void blurImage(RgbaImage& img, double radiusX, double radiusY, bool expand, int* padXOut, int* padYOut)
{
    const auto rx = boxesForRadius(radiusX);
    const auto ry = boxesForRadius(radiusY);
    int padX = 0;
    int padY = 0;
    if (expand) {
        padX = rx[0] + rx[1] + rx[2];
        padY = ry[0] + ry[1] + ry[2];
    }
    if (padXOut) {
        *padXOut = padX;
    }
    if (padYOut) {
        *padYOut = padY;
    }
    if (img.empty() || (padX == 0 && padY == 0 && rx[0] + rx[1] + rx[2] == 0 && ry[0] + ry[1] + ry[2] == 0)) {
        return;
    }
    if (img.width + 2 * padX > kMaxSide || img.height + 2 * padY > kMaxSide) {
        return;
    }
    PremulBuffer b = toPremul(img, padX, padY);
    blurPremul(b, rx, ry, !expand);
    img = fromPremul(b);
}

void sharpenImage(RgbaImage& img, double amount, double radiusX, double radiusY)
{
    if (img.empty() || amount <= 0.0) {
        return;
    }
    RgbaImage blurred = img;
    blurImage(blurred, radiusX, radiusY, false);
    parallelFor(static_cast<int>(img.pixels.size() / 4), 16384, [&](int p0, int p1) {
        for (std::size_t i = sz(p0) * 4; i < sz(p1) * 4; i += 4) {
            for (std::size_t c = 0; c < 3; ++c) {
                const double v = img.pixels[i + c];
                img.pixels[i + c] = clamp8(v + amount * (v - blurred.pixels[i + c]));
            }
        }
    });
}

RgbaImage resampleAffine(const RgbaImage& src, int outWidth, int outHeight, double a, double b, double c, double d,
                         double e, double f)
{
    RgbaImage out(std::max(1, outWidth), std::max(1, outHeight), 0, 0, 0, 0);
    if (src.empty()) {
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
