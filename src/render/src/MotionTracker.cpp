#include "destiny/render/MotionTracker.h"

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"
#include "destiny/render/Placement.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace destiny::render {

using namespace destiny::model;

namespace {

constexpr double kPi = 3.14159265358979323846;

float bilinear(const std::vector<float>& l, int w, int h, double x, double y)
{
    // Pixel centres at +0.5; edges clamped.
    const double fx = std::clamp(x - 0.5, 0.0, static_cast<double>(w - 1));
    const double fy = std::clamp(y - 0.5, 0.0, static_cast<double>(h - 1));
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const double tx = fx - x0, ty = fy - y0;
    auto at = [&](int xx, int yy) { return static_cast<double>(l[static_cast<std::size_t>(yy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(xx)]); };
    const double a = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
    const double b = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
    return static_cast<float>(a + (b - a) * ty);
}

/// Sub-pixel peak of three scores around the best (parabola).
double parabola(double left, double mid, double right)
{
    const double d = left - 2 * mid + right;
    return std::abs(d) < 1e-12 ? 0.0 : std::clamp(0.5 * (left - right) / d, -0.5, 0.5);
}

} // namespace

std::vector<float> lumaOf(const RgbaImage& img)
{
    std::vector<float> out(static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const std::uint8_t* p = &img.pixels[i * 4];
        out[i] = static_cast<float>((0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0);
    }
    return out;
}

PointTracker::Patch PointTracker::patchAt(const std::vector<float>& luma, int w, int h, double cx, double cy) const
{
    const int n = m_s.patternSize;
    Patch p;
    p.v.resize(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    double sum = 0;
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const float v = bilinear(luma, w, h, cx - n / 2.0 + i + 0.5, cy - n / 2.0 + j + 0.5);
            p.v[static_cast<std::size_t>(j * n + i)] = v;
            sum += v;
        }
    }
    const auto mean = static_cast<float>(sum / static_cast<double>(p.v.size()));
    double sq = 0;
    for (float& v : p.v) {
        v -= mean;
        sq += static_cast<double>(v) * v;
    }
    p.norm = std::sqrt(sq);
    return p;
}

PointTracker::PointTracker(const RgbaImage& first, double x, double y, TrackerSettings settings)
    : m_s(settings), m_x(x), m_y(y)
{
    m_s.patternSize = std::clamp(m_s.patternSize, 4, 1000);
    m_s.searchSize = std::clamp(m_s.searchSize, m_s.patternSize + 2, 2000);
    const std::vector<float> l = lumaOf(first);
    m_first = patchAt(l, first.width, first.height, x, y);
    m_last = m_first;
    // Less than about 1.5 % contrast on average: nothing to lock onto.
    m_featureless = m_first.norm / std::sqrt(static_cast<double>(m_first.v.size())) < 0.015;
}

PointTracker::Step PointTracker::next(const RgbaImage& frame)
{
    Step out;
    const int w = frame.width, h = frame.height;
    if (w <= 0 || h <= 0) {
        out.lost = true;
        out.point = {m_x, m_y, 0.0};
        return out;
    }
    const std::vector<float> l = lumaOf(frame);
    const int n = m_s.patternSize;
    const int radius = std::max(1, (m_s.searchSize - n) / 2);
    // Expected place: where it was plus its last motion.
    const double px = m_x + m_vx, py = m_y + m_vy;
    const int bx = static_cast<int>(std::lround(px)), by = static_cast<int>(std::lround(py));
    const int side = 2 * radius + 1;
    std::vector<double> scoreFirst(static_cast<std::size_t>(side * side), -1.0);
    std::vector<double> scoreLast(static_cast<std::size_t>(side * side), -1.0);
    // Pixel (x, y) of the frame, clamped (the pattern may reach outside).
    auto pix = [&](int x, int y) {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return l[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
    };
    parallelFor(side, 4, [&](int r0, int r1) {
        std::vector<float> win(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
        for (int dy = r0; dy < r1; ++dy) {
            for (int dx = 0; dx < side; ++dx) {
                // The candidate centre (bx + dx - radius, by + dy - radius), pattern pixels around it.
                const int x0 = bx + dx - radius - n / 2, y0 = by + dy - radius - n / 2;
                double sum = 0;
                for (int j = 0; j < n; ++j) {
                    for (int i = 0; i < n; ++i) {
                        const float v = pix(x0 + i, y0 + j);
                        win[static_cast<std::size_t>(j * n + i)] = v;
                        sum += v;
                    }
                }
                const double mean = sum / static_cast<double>(win.size());
                double sq = 0, c1 = 0, c2 = 0;
                for (std::size_t k = 0; k < win.size(); ++k) {
                    const double v = win[k] - mean;
                    sq += v * v;
                    c1 += v * m_first.v[k];
                    c2 += v * m_last.v[k];
                }
                const double norm = std::sqrt(sq);
                const std::size_t at = static_cast<std::size_t>(dy * side + dx);
                if (norm > 1e-9 && m_first.norm > 1e-9) {
                    scoreFirst[at] = c1 / (norm * m_first.norm);
                    scoreLast[at] = m_last.norm > 1e-9 ? c2 / (norm * m_last.norm) : -1.0;
                }
            }
        }
    });
    // The better of matching the original pattern and the last one.
    auto best = [&](const std::vector<double>& s) {
        std::size_t b = 0;
        for (std::size_t i = 1; i < s.size(); ++i) {
            if (s[i] > s[b]) {
                b = i;
            }
        }
        return b;
    };
    const std::size_t bf = best(scoreFirst), bl = best(scoreLast);
    const bool useFirst = scoreFirst[bf] >= scoreLast[bl] - 0.02; // prefer the original (no drift)
    const std::vector<double>& s = useFirst ? scoreFirst : scoreLast;
    const std::size_t b = useFirst ? bf : bl;
    const int ix = static_cast<int>(b % static_cast<std::size_t>(side)), iy = static_cast<int>(b / static_cast<std::size_t>(side));
    auto score = [&](int x, int y) {
        x = std::clamp(x, 0, side - 1);
        y = std::clamp(y, 0, side - 1);
        return s[static_cast<std::size_t>(y * side + x)];
    };
    const double sx = ix > 0 && ix < side - 1 ? parabola(score(ix - 1, iy), score(ix, iy), score(ix + 1, iy)) : 0.0;
    const double sy = iy > 0 && iy < side - 1 ? parabola(score(ix, iy - 1), score(ix, iy), score(ix, iy + 1)) : 0.0;
    // Integer candidate centres are pixel corners + n/2: the pattern was taken around (m_x, m_y) exactly.
    const double fracX = n % 2 == 0 ? 0.0 : 0.5, fracY = fracX;
    const double nx = bx + ix - radius + sx + fracX, ny = by + iy - radius + sy + fracY;
    const double confidence = std::clamp(s[b], 0.0, 1.0);
    out.point = {nx, ny, confidence};
    out.lost = confidence < m_s.minConfidence || m_featureless;
    if (!out.lost) {
        m_vx = nx - m_x;
        m_vy = ny - m_y;
        m_x = nx;
        m_y = ny;
        m_last = patchAt(l, w, h, nx, ny);
    }
    return out;
}

std::optional<std::array<double, 2>> trackedPosition(const Project& project, const Clip& clip, std::int64_t localFrame,
                                                      const TrackPoint& point)
{
    const auto base = pictureBaseSize(project, clip);
    const MediaAsset* asset = clip.asset ? project.assets().find(*clip.asset) : nullptr;
    if (!base || !asset || !asset->info || !asset->info->video) {
        return std::nullopt;
    }
    const double srcW = asset->info->video->displayWidth(), srcH = asset->info->video->displayHeight();
    if (srcW <= 0 || srcH <= 0) {
        return std::nullopt;
    }
    // Video pixels -> the object's own pixels (its picture fitted into the frame), then placed.
    const double ox = (point.x / srcW - 0.5) * base->width, oy = (point.y / srcH - 0.5) * base->height;
    const double fps = project.settings.frameRate.rational().toDouble();
    const Transform t = worldTransformAt(project.mainScene().timeline, clip, clip.start + localFrame, fps);
    const double r = t.rotation * kPi / 180.0;
    const double x = ox * t.scaleX, y = oy * t.scaleY;
    return std::array<double, 2>{t.x + x * std::cos(r) - y * std::sin(r), t.y + x * std::sin(r) + y * std::cos(r)};
}

std::vector<TrackKey> trackToTarget(const Project& project, const Clip& source, const MotionTrack& track,
                                    const Clip& target, bool keepOffset, std::string* error)
{
    auto fail = [&](const char* message) {
        if (error) {
            *error = message;
        }
        return std::vector<TrackKey>{};
    };
    if (target.id == source.id) {
        return fail("追跡した動画そのものには適用できません");
    }
    if (!isVisual(target.kind)) {
        return fail("配置を持つオブジェクトにだけ適用できます");
    }
    if (target.pathFollow.path) {
        return fail("パスに沿って移動しているオブジェクトには適用できません");
    }
    const Timeline& tl = project.mainScene().timeline;
    const double fps = project.settings.frameRate.rational().toDouble();
    std::vector<TrackKey> out;
    std::optional<std::array<double, 2>> offset;
    for (const auto& [f, p] : track.points) {
        const std::int64_t frame = source.start + f; // timeline frame
        if (f < 0 || f >= source.duration || frame < target.start || frame >= target.end()) {
            continue;
        }
        const auto pos = trackedPosition(project, source, f, p);
        if (!pos) {
            return fail("動画の大きさがわかりません（素材を確認してください）");
        }
        std::array<double, 2> world = *pos;
        if (!offset) {
            offset = std::array<double, 2>{0, 0};
            if (keepOffset) {
                const Transform now = worldTransformAt(tl, target, frame, fps);
                *offset = {now.x - world[0], now.y - world[1]};
            }
        }
        world[0] += (*offset)[0];
        world[1] += (*offset)[1];
        // Into the target's own values (its parent's axes).
        const Transform parent = parentTransformAt(tl, target, frame, fps);
        const double dx = world[0] - parent.x, dy = world[1] - parent.y;
        const double r = -parent.rotation * kPi / 180.0;
        const double lx = (dx * std::cos(r) - dy * std::sin(r)) / parent.scaleX;
        const double ly = (dx * std::sin(r) + dy * std::cos(r)) / parent.scaleY;
        out.push_back({frame - target.start, lx, ly});
    }
    if (out.empty()) {
        return fail("追跡した点が適用先の時間に重なっていません");
    }
    return out;
}

std::vector<TrackKey> trackToEffectPoint(const Project& project, const Clip& video, const MotionTrack& track,
                                         const Uuid& effect, const std::string& key, bool keepOffset,
                                         std::string* error)
{
    auto fail = [&](const char* message) {
        if (error) {
            *error = message;
        }
        return std::vector<TrackKey>{};
    };
    const auto it = std::find_if(video.effects.begin(), video.effects.end(), [&](const Effect& e) { return e.id == effect; });
    if (it == video.effects.end()) {
        return fail("エフェクトが見つかりません");
    }
    const auto base = pictureBaseSize(project, video);
    const MediaAsset* asset = video.asset ? project.assets().find(*video.asset) : nullptr;
    if (!base || !asset || !asset->info || !asset->info->video || asset->info->video->displayWidth() <= 0 ||
        asset->info->video->displayHeight() <= 0) {
        return fail("動画の大きさがわかりません（素材を確認してください）");
    }
    const double srcW = asset->info->video->displayWidth(), srcH = asset->info->video->displayHeight();
    std::vector<TrackKey> out;
    std::optional<std::array<double, 2>> offset;
    for (const auto& [f, p] : track.points) {
        if (f < 0 || f >= video.duration) {
            continue;
        }
        // Effect points are in the object's own pixels (at scale 100%) from the picture's centre.
        double x = (p.x / srcW - 0.5) * base->width, y = (p.y / srcH - 0.5) * base->height;
        if (!offset) {
            offset = std::array<double, 2>{0, 0};
            if (keepOffset) {
                const Effect now = effectAt(*it, static_cast<double>(f));
                *offset = {now.value(key + ".x") - x, now.value(key + ".y") - y};
            }
        }
        out.push_back({f, x + (*offset)[0], y + (*offset)[1]});
    }
    if (out.empty()) {
        return fail("追跡した点がありません");
    }
    return out;
}

} // namespace destiny::render
