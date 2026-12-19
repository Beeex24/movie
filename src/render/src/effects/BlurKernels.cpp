#include "BlurKernels.h"

#include "destiny/render/Parallel.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

std::size_t sz(int v)
{
    return static_cast<std::size_t>(v);
}

constexpr double kPiF = 3.14159265358979323846;

std::uint8_t to8(float v)
{
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
}

/// Range of t for a smear mode: positions p + t * vector.
void tRange(SmearMode mode, double& t0, double& t1)
{
    switch (mode) {
    case SmearMode::Both:
        t0 = -0.5;
        t1 = 0.5;
        break;
    case SmearMode::Forward: // reads behind: the picture is smeared forwards
        t0 = -1.0;
        t1 = 0.0;
        break;
    case SmearMode::Backward:
        t0 = 0.0;
        t1 = 1.0;
        break;
    }
}

/// Runs `fn(x, y, out)` for every pixel into a new buffer, then swaps it in.
template <typename Fn>
void mapPixels(PremulImage& img, Fn&& fn)
{
    PremulImage out;
    out.width = img.width;
    out.height = img.height;
    out.v.assign(img.v.size(), 0.0f);
    parallelFor(img.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < img.width; ++x) {
                fn(x, y, out.at(x, y));
            }
        }
    });
    img.v.swap(out.v);
}

/// A fixed source offset and its weight: out(p) = sum w * in(p + (dx, dy)).
struct Tap {
    int dx;
    int dy;
    float w;
};

/// Bilinear taps for samples at fractional offsets (each with `weight`),
/// merged where they land on the same pixel.
std::vector<Tap> bilinearTaps(const std::vector<std::pair<double, double>>& offsets, float weight)
{
    std::vector<Tap> taps;
    auto add = [&](int dx, int dy, float w) {
        if (w <= 0.0f) {
            return;
        }
        for (Tap& t : taps) {
            if (t.dx == dx && t.dy == dy) {
                t.w += w;
                return;
            }
        }
        taps.push_back({dx, dy, w});
    };
    for (const auto& [ox, oy] : offsets) {
        const double fx = std::floor(ox);
        const double fy = std::floor(oy);
        const auto ax = static_cast<float>(ox - fx);
        const auto ay = static_cast<float>(oy - fy);
        const int x0 = static_cast<int>(fx);
        const int y0 = static_cast<int>(fy);
        add(x0, y0, weight * (1 - ax) * (1 - ay));
        add(x0 + 1, y0, weight * ax * (1 - ay));
        add(x0, y0 + 1, weight * (1 - ax) * ay);
        add(x0 + 1, y0 + 1, weight * ax * ay);
    }
    return taps;
}

/// Applies fixed taps to every pixel (in place). The source is copied into
/// a margin as wide as the farthest tap (transparent, or the edge pixels when
/// `clampEdges`), so the inner loop needs no bounds checks.
void gather(PremulImage& img, const std::vector<Tap>& taps, bool clampEdges)
{
    if (taps.empty() || img.width <= 0 || img.height <= 0) {
        return;
    }
    int mx = 0;
    int my = 0;
    for (const Tap& t : taps) {
        mx = std::max(mx, std::abs(t.dx));
        my = std::max(my, std::abs(t.dy));
    }
    const int pw = img.width + 2 * mx;
    const int ph = img.height + 2 * my;
    std::vector<float> pad(sz(pw) * sz(ph) * 4, 0.0f);
    parallelFor(ph, 16, [&](int y0, int y1) {
        for (int py = y0; py < y1; ++py) {
            int sy = py - my;
            if (sy < 0 || sy >= img.height) {
                if (!clampEdges) {
                    continue;
                }
                sy = std::clamp(sy, 0, img.height - 1);
            }
            float* d = &pad[sz(py) * sz(pw) * 4];
            for (int px = 0; px < pw; ++px) {
                int sx = px - mx;
                if (sx < 0 || sx >= img.width) {
                    if (!clampEdges) {
                        continue;
                    }
                    sx = std::clamp(sx, 0, img.width - 1);
                }
                std::copy(img.at(sx, sy), img.at(sx, sy) + 4, d + sz(px) * 4);
            }
        }
    });
    // Offsets into the padded buffer, in floats.
    std::vector<std::ptrdiff_t> offs(taps.size());
    for (std::size_t i = 0; i < taps.size(); ++i) {
        offs[i] = (static_cast<std::ptrdiff_t>(taps[i].dy) * pw + taps[i].dx) * 4;
    }
    parallelFor(img.height, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* base = &pad[(sz(y + my) * sz(pw) + sz(mx)) * 4];
            float* out = img.at(0, y);
            for (int x = 0; x < img.width; ++x) {
                const float* c = base + sz(x) * 4;
                float a0 = 0, a1 = 0, a2 = 0, a3 = 0;
                for (std::size_t i = 0; i < taps.size(); ++i) {
                    const float* p = c + offs[i];
                    const float w = taps[i].w;
                    a0 += p[0] * w;
                    a1 += p[1] * w;
                    a2 += p[2] * w;
                    a3 += p[3] * w;
                }
                float* o = out + sz(x) * 4;
                o[0] = a0;
                o[1] = a1;
                o[2] = a2;
                o[3] = a3;
            }
        }
    });
}

} // namespace

PremulImage PremulImage::from(const RgbaImage& src, int padX, int padY)
{
    PremulImage p;
    p.width = src.width + 2 * padX;
    p.height = src.height + 2 * padY;
    p.v.assign(sz(p.width) * sz(p.height) * 4, 0.0f);
    parallelFor(src.height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const std::uint8_t* s = src.pixel(0, y);
            float* d = p.at(padX, y + padY);
            for (int x = 0; x < src.width; ++x, s += 4, d += 4) {
                const float a = s[3];
                d[0] = s[0] * a / 255.0f;
                d[1] = s[1] * a / 255.0f;
                d[2] = s[2] * a / 255.0f;
                d[3] = a;
            }
        }
    });
    return p;
}

RgbaImage PremulImage::toRgba() const
{
    RgbaImage out(width, height, 0, 0, 0, 0);
    parallelFor(height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* s = at(0, y);
            std::uint8_t* d = out.pixel(0, y);
            for (int x = 0; x < width; ++x, s += 4, d += 4) {
                if (s[3] < 0.5f) {
                    continue;
                }
                const float k = 255.0f / s[3];
                d[0] = to8(s[0] * k);
                d[1] = to8(s[1] * k);
                d[2] = to8(s[2] * k);
                d[3] = to8(s[3]);
            }
        }
    });
    return out;
}

void PremulImage::sample(double x, double y, bool clampEdges, float out[4]) const
{
    const double fx = x - 0.5;
    const double fy = y - 0.5;
    const double flx = std::floor(fx);
    const double fly = std::floor(fy);
    const float ax = static_cast<float>(fx - flx);
    const float ay = static_cast<float>(fy - fly);
    const int x0 = static_cast<int>(flx);
    const int y0 = static_cast<int>(fly);
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    const float w[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
    const int xs[4] = {x0, x0 + 1, x0, x0 + 1};
    const int ys[4] = {y0, y0, y0 + 1, y0 + 1};
    for (int i = 0; i < 4; ++i) {
        int px = xs[i];
        int py = ys[i];
        if (px < 0 || py < 0 || px >= width || py >= height) {
            if (!clampEdges) {
                continue;
            }
            px = std::clamp(px, 0, width - 1);
            py = std::clamp(py, 0, height - 1);
        }
        const float* p = at(px, py);
        out[0] += p[0] * w[i];
        out[1] += p[1] * w[i];
        out[2] += p[2] * w[i];
        out[3] += p[3] * w[i];
    }
}

SmearMode smearModeFromChoice(double choice) noexcept
{
    const auto i = static_cast<int>(std::lround(choice));
    return i == 1 ? SmearMode::Forward : i == 2 ? SmearMode::Backward : SmearMode::Both;
}

void lineBlur(PremulImage& img, double dx, double dy, SmearMode mode, int samples, int passes)
{
    samples = std::clamp(samples, 2, 256);
    passes = std::clamp(passes, 1, 4);
    if (img.width <= 0 || img.height <= 0 || std::hypot(dx, dy) < 0.25) {
        return;
    }
    double t0 = 0;
    double t1 = 0;
    tRange(mode, t0, t1);
    double vx = dx;
    double vy = dy;
    for (int pass = 0; pass < passes; ++pass) {
        // The direction is the same for every pixel: the sample offsets are
        // fixed taps. Later passes fill the gaps between the first samples.
        std::vector<std::pair<double, double>> offsets;
        for (int i = 0; i < samples; ++i) {
            const double t = t0 + (t1 - t0) * i / (samples - 1);
            offsets.emplace_back(vx * t, vy * t);
        }
        gather(img, bilinearTaps(offsets, 1.0f / static_cast<float>(samples)), false);
        vx /= samples;
        vy /= samples;
        // Following passes are centred on the pixel (they only smooth the steps).
        t0 = -0.5;
        t1 = 0.5;
        if (std::hypot(vx, vy) < 0.25) {
            break;
        }
    }
}

void radialBlur(PremulImage& img, double cx, double cy, double strength, double innerRadius, SmearMode mode,
                int samples, int passes)
{
    samples = std::clamp(samples, 2, 256);
    passes = std::clamp(passes, 1, 4);
    if (img.width <= 0 || img.height <= 0 || strength <= 0.0) {
        return;
    }
    double t0 = 0;
    double t1 = 0;
    tRange(mode, t0, t1);
    double s = strength;
    for (int pass = 0; pass < passes; ++pass) {
        const double ks = s;
        const double a0 = t0;
        const double span = t1 - t0;
        const PremulImage src = img;
        const int w = src.width;
        const int h = src.height;
        mapPixels(img, [&](int x, int y, float* o) {
            const double dx = x + 0.5 - cx;
            const double dy = y + 0.5 - cy;
            double k = ks;
            if (innerRadius > 0.0) {
                const double r = std::min(1.0, std::hypot(dx, dy) / innerRadius);
                k *= r * r * (3.0 - 2.0 * r); // fades in from the centre
            }
            if (k <= 0.0) {
                const float* p = src.at(x, y);
                std::copy(p, p + 4, o);
                return;
            }
            // Short streaks (near the centre, later passes) need fewer
            // samples: about one per pixel of streak, at most `samples`.
            const double streak = k * span * std::hypot(dx, dy);
            const int n = std::clamp(static_cast<int>(std::ceil(streak)) + 1, 2, samples);
            const double nstep = 1.0 / (n - 1);
            float acc[4] = {0, 0, 0, 0};
            // Sample positions in pixel-index space (centre of pixel i at i).
            const float bx = static_cast<float>(cx - 0.5);
            const float by = static_cast<float>(cy - 0.5);
            const auto fdx = static_cast<float>(dx);
            const auto fdy = static_cast<float>(dy);
            for (int i = 0; i < n; ++i) {
                // Positions on the line through the centre: scale the offset.
                const auto f = static_cast<float>(1.0 + k * (a0 + span * i * nstep));
                const float sx = bx + fdx * f;
                const float sy = by + fdy * f;
                const float flx = std::floor(sx);
                const float fly = std::floor(sy);
                const int x0 = static_cast<int>(flx);
                const int y0 = static_cast<int>(fly);
                const float ax = sx - flx;
                const float ay = sy - fly;
                if (x0 >= 0 && y0 >= 0 && x0 + 1 < w && y0 + 1 < h) { // fast path: all four inside
                    const float* p00 = src.at(x0, y0);
                    const float* p10 = p00 + 4;
                    const float* p01 = src.at(x0, y0 + 1);
                    const float* p11 = p01 + 4;
                    const float w00 = (1 - ax) * (1 - ay);
                    const float w10 = ax * (1 - ay);
                    const float w01 = (1 - ax) * ay;
                    const float w11 = ax * ay;
                    for (int c = 0; c < 4; ++c) {
                        acc[c] += p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
                    }
                } else {
                    float sm[4];
                    src.sample(sx + 0.5, sy + 0.5, false, sm);
                    for (int c = 0; c < 4; ++c) {
                        acc[c] += sm[c];
                    }
                }
            }
            const float invn = 1.0f / static_cast<float>(n);
            for (int c = 0; c < 4; ++c) {
                o[c] = acc[c] * invn;
            }
        });
        s /= samples;
        t0 = -0.5;
        t1 = 0.5;
        if (s < 1e-4) {
            break;
        }
    }
}

namespace {

/// Separable box blur of radius r over all 4 channels (one pass per axis).
void boxBlur(PremulImage& img, int r, bool clampEdges)
{
    if (r <= 0) {
        return;
    }
    const int w = img.width;
    const int h = img.height;
    auto run = [&](bool horizontal) {
        const int lines = horizontal ? h : w;
        const int len = horizontal ? w : h;
        parallelFor(lines, 8, [&](int l0, int l1) {
            std::vector<float> line(sz(len) * 4);
            for (int l = l0; l < l1; ++l) {
                auto px = [&](int i) { return horizontal ? img.at(i, l) : img.at(l, i); };
                for (int i = 0; i < len; ++i) {
                    std::copy(px(i), px(i) + 4, &line[sz(i) * 4]);
                }
                auto get = [&](int i, int c) -> double {
                    if (i < 0 || i >= len) {
                        if (!clampEdges) {
                            return 0.0;
                        }
                        i = std::clamp(i, 0, len - 1);
                    }
                    return line[sz(i) * 4 + sz(c)];
                };
                double sum[4] = {0, 0, 0, 0};
                for (int i = -r; i <= r; ++i) {
                    for (int c = 0; c < 4; ++c) {
                        sum[c] += get(i, c);
                    }
                }
                const double inv = 1.0 / (2 * r + 1);
                for (int i = 0; i < len; ++i) {
                    float* d = px(i);
                    for (int c = 0; c < 4; ++c) {
                        d[c] = static_cast<float>(sum[c] * inv);
                        sum[c] += get(i + r + 1, c) - get(i - r, c);
                    }
                }
            }
        });
    };
    run(true);
    run(false);
}

} // namespace

void lensBlur(PremulImage& img, double radius, int samples, double highlight, bool clampEdges)
{
    samples = std::clamp(samples, 8, 512);
    if (img.width <= 0 || img.height <= 0 || radius < 0.5) {
        return;
    }
    // Golden-angle (Vogel) spiral: evenly spread points over the disc.
    std::vector<double> ox(sz(samples));
    std::vector<double> oy(sz(samples));
    const double golden = 2.39996322972865332;
    for (int i = 0; i < samples; ++i) {
        const double r = radius * std::sqrt((i + 0.5) / samples);
        ox[sz(i)] = r * std::cos(i * golden);
        oy[sz(i)] = r * std::sin(i * golden);
    }
    // Highlights weigh more: weighted colour (premul x w, alpha x w) and the
    // plain alpha, both pre-smoothed by about the spacing of the points so a
    // small bright spot fills the whole disc instead of a few dots.
    const float boost = static_cast<float>(std::clamp(highlight, 0.0, 1.0) * 8.0);
    PremulImage weighted = img;
    PremulImage alpha = img;
    for (std::size_t i = 0; i < weighted.v.size(); i += 4) {
        float* p = &weighted.v[i];
        float w = 1.0f;
        if (boost > 0.0f && p[3] > 0.0f) {
            const float lum = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / p[3]; // straight, 0..1
            const float l2 = lum * lum;
            w += boost * l2 * l2;
        }
        p[0] *= w;
        p[1] *= w;
        p[2] *= w;
        p[3] *= w;
    }
    const int pre = static_cast<int>(std::lround(radius * std::sqrt(kPiF / samples) / 2.0));
    boxBlur(weighted, pre, clampEdges);
    boxBlur(alpha, pre, clampEdges);
    std::vector<std::pair<double, double>> offsets;
    for (std::size_t i = 0; i < ox.size(); ++i) {
        // Whole pixels: the pre-smoothing already fills the gaps (one tap per point).
        offsets.emplace_back(std::round(ox[i]), std::round(oy[i]));
    }
    const auto taps = bilinearTaps(offsets, 1.0f / static_cast<float>(samples));
    gather(weighted, taps, clampEdges);
    gather(alpha, taps, clampEdges);
    parallelFor(img.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < img.width; ++x) {
                const float* wv = weighted.at(x, y);
                float* o = img.at(x, y);
                const float a = alpha.at(x, y)[3];
                o[3] = a;
                // Weighted straight colour, premultiplied by the plain alpha.
                const float k = wv[3] > 0.0f ? a / wv[3] : 0.0f;
                o[0] = wv[0] * k;
                o[1] = wv[1] * k;
                o[2] = wv[2] * k;
            }
        }
    });
}

} // namespace destiny::render::builtin
