#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"

#include "destiny/core/MulDiv.h"
#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"

#include <algorithm>
#include <cmath>

namespace destiny::render {

using namespace destiny::model;

Rect fitRect(int srcWidth, int srcHeight, int boxWidth, int boxHeight)
{
    if (srcWidth <= 0 || srcHeight <= 0 || boxWidth <= 0 || boxHeight <= 0) {
        return {0, 0, std::max(0, boxWidth), std::max(0, boxHeight)};
    }
    // Integer arithmetic: w/h = srcW/srcH, maximal inside the box.
    int w = boxWidth;
    int h = static_cast<int>(mulDiv(srcHeight, boxWidth, srcWidth, Rounding::Nearest).value_or(boxHeight));
    if (h > boxHeight) {
        h = boxHeight;
        w = static_cast<int>(mulDiv(srcWidth, boxHeight, srcHeight, Rounding::Nearest).value_or(boxWidth));
    }
    w = std::clamp(w, 1, boxWidth);
    h = std::clamp(h, 1, boxHeight);
    return {(boxWidth - w) / 2, (boxHeight - h) / 2, w, h};
}

std::optional<Rect> pictureBaseSize(const Project& project, const Clip& clip)
{
    if (clip.kind != ClipKind::Video && clip.kind != ClipKind::Image) {
        return std::nullopt;
    }
    const MediaAsset* asset = clip.asset ? project.assets().find(*clip.asset) : nullptr;
    if (!asset || !asset->info || !asset->info->video) {
        return std::nullopt;
    }
    const auto& v = *asset->info->video;
    return fitRect(v.displayWidth(), v.displayHeight(), project.settings.width, project.settings.height);
}

Rect centeredRect(double centerX, double centerY, int width, int height)
{
    return {static_cast<int>(std::lround(centerX - width / 2.0)), static_cast<int>(std::lround(centerY - height / 2.0)),
            width, height};
}

FramePlan buildFramePlan(const Project& project, std::int64_t frame, int canvasWidth, int canvasHeight)
{
    FramePlan plan;
    plan.frame = frame;
    plan.width = canvasWidth;
    plan.height = canvasHeight;
    const auto& st = project.settings;
    const FrameRate& rate = st.frameRate;
    const MediaLibrary& lib = project.assets();
    // Preview at reduced resolution: everything is scaled uniformly.
    const double canvasScale = st.width > 0 ? static_cast<double>(canvasWidth) / st.width : 1.0;
    // Upper bound for decoded layer sizes (extreme zoom must not exhaust memory).
    const int maxSide = std::max(16384, 4 * std::max(canvasWidth, canvasHeight));

    for (const Track& track : project.mainScene().timeline.tracks) {
        if (track.kind != TrackKind::Video || !track.visible) {
            continue;
        }
        // Clips are sorted and never overlap: at most one is active.
        const auto it = std::find_if(track.clips.begin(), track.clips.end(),
                                     [frame](const Clip& c) { return c.start <= frame && frame < c.end(); });
        if (it == track.clips.end() || !it->enabled) {
            continue;
        }
        const Clip& clip = *it;
        const Transform t = transformAt(clip, static_cast<double>(frame - clip.start));
        Layer layer;
        layer.clip = clip.id;
        layer.asset = clip.asset;
        layer.centerX = canvasWidth / 2.0 + t.x * canvasScale;
        layer.centerY = canvasHeight / 2.0 + t.y * canvasScale;
        layer.rotation = t.rotation;
        layer.opacity = std::clamp(t.opacity * fadeFactor(clip, frame), 0.0, 1.0);
        if (layer.opacity <= 0.0) {
            continue; // fully transparent: nothing to decode
        }
        for (const auto& e : clip.effects) {
            if (e.enabled) {
                layer.effects.push_back(effectAt(e, static_cast<double>(frame - clip.start)));
            }
        }
        const double fps = rate.rational().toDouble();
        if (!layer.effects.empty()) { // otherwise identical plans stay equal (no re-render)
            layer.effectContext.localSeconds = static_cast<double>(frame - clip.start) / fps;
        layer.effectContext.remainingSeconds = static_cast<double>(clip.end() - 1 - frame) / fps;
        layer.effectContext.scaleX = t.scaleX * canvasScale;
        layer.effectContext.scaleY = t.scaleY * canvasScale;
        }

        if (clip.kind == ClipKind::Text) {
            layer.kind = LayerKind::Text;
            layer.text = clip.text;
            layer.textStyle = clip.textStyle;
            layer.textScaleX = t.scaleX * canvasScale;
            layer.textScaleY = t.scaleY * canvasScale;
            layer.rect = centeredRect(layer.centerX, layer.centerY, 0, 0);
            plan.layers.push_back(std::move(layer));
            continue;
        }

        const MediaAsset* asset = clip.asset ? lib.find(*clip.asset) : nullptr;
        const bool usable = asset && asset->info && asset->info->video && asset->status == AssetStatus::Ready;
        // Base size: fitted into the project frame, in project pixels.
        Rect base{0, 0, st.width, st.height};
        if (asset && asset->info && asset->info->video) {
            const auto& v = *asset->info->video;
            base = fitRect(v.displayWidth(), v.displayHeight(), st.width, st.height);
        }
        const int w = std::clamp(static_cast<int>(std::lround(base.width * t.scaleX * canvasScale)), 1, maxSide);
        const int h = std::clamp(static_cast<int>(std::lround(base.height * t.scaleY * canvasScale)), 1, maxSide);
        layer.rect = centeredRect(layer.centerX, layer.centerY, w, h);

        if (!usable) {
            layer.kind = LayerKind::Placeholder;
            layer.text = asset ? asset->displayName() : clip.name;
            layer.analyzing = asset && asset->status == AssetStatus::Analyzing;
            plan.layers.push_back(std::move(layer));
            continue;
        }
        layer.kind = LayerKind::Picture;
        if (clip.kind == ClipKind::Video) {
            const auto offset = frameToTime(frame - clip.start, rate).value_or(Time::zero());
            layer.sourceTime = clip.sourceIn.checkedAdd(offset).value_or(clip.sourceIn);
        }
        plan.layers.push_back(std::move(layer));
    }
    return plan;
}

EffectedImage applyLayerEffects(const Layer& layer, RgbaImage image)
{
    EffectedImage out;
    out.image = std::move(image);
    if (layer.effects.empty()) {
        return out;
    }
    applyVideoEffects(out, layer.effects, layer.effectContext);
    const double rad = layer.rotation * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double ox = out.offsetX;
    const double oy = out.offsetY;
    out.offsetX = ox * cs - oy * sn;
    out.offsetY = ox * sn + oy * cs;
    return out;
}

void compositeLayer(RgbaImage& canvas, const RgbaImage& layer, const Rect& rect, double opacity)
{
    if (canvas.empty() || layer.empty() || opacity <= 0.0) {
        return;
    }
    const int alphaScale = static_cast<int>(std::lround(std::clamp(opacity, 0.0, 1.0) * 256.0)); // 0..256
    const int w = std::min(rect.width, layer.width);
    const int h = std::min(rect.height, layer.height);
    const int x0 = std::max(0, -rect.x);
    const int y0 = std::max(0, -rect.y);
    const int x1 = std::min(w, canvas.width - rect.x);
    const int y1 = std::min(h, canvas.height - rect.y);
    parallelFor(y1 - y0, 32, [&](int r0, int r1) {
    for (int y = y0 + r0; y < y0 + r1; ++y) {
        const std::uint8_t* src = layer.pixel(x0, y);
        std::uint8_t* dst = canvas.pixel(rect.x + x0, rect.y + y);
        for (int x = x0; x < x1; ++x, src += 4, dst += 4) {
            const int a = (src[3] * alphaScale) >> 8; // 0..255
            if (a == 0) {
                continue;
            }
            if (a == 255) {
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                dst[3] = 255;
                continue;
            }
            const int inv = 255 - a;
            for (int c = 0; c < 3; ++c) {
                dst[c] = static_cast<std::uint8_t>((src[c] * a + dst[c] * inv + 127) / 255);
            }
            dst[3] = static_cast<std::uint8_t>(std::min(255, a + (dst[3] * inv + 127) / 255));
        }
    }
    });
}

} // namespace destiny::render

namespace destiny::render {

void compositeTransformed(RgbaImage& canvas, const RgbaImage& layer, double centerX, double centerY,
                          double rotationDegrees, double opacity)
{
    if (canvas.empty() || layer.empty() || opacity <= 0.0) {
        return;
    }
    double turns = std::fmod(rotationDegrees, 360.0);
    if (turns < 0) {
        turns += 360.0;
    }
    if (std::abs(turns) < 1e-9 || std::abs(turns - 360.0) < 1e-9) {
        compositeLayer(canvas, layer, centeredRect(centerX, centerY, layer.width, layer.height), opacity);
        return;
    }
    const double rad = turns * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double hw = layer.width / 2.0;
    const double hh = layer.height / 2.0;

    // Bounding box of the rotated image on the canvas.
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
    for (const auto& [px, py] : {std::pair{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}}) {
        const double x = centerX + px * cs - py * sn;
        const double y = centerY + px * sn + py * cs;
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(minX)));
    const int y0 = std::max(0, static_cast<int>(std::floor(minY)));
    const int x1 = std::min(canvas.width - 1, static_cast<int>(std::ceil(maxX)));
    const int y1 = std::min(canvas.height - 1, static_cast<int>(std::ceil(maxY)));
    const double op = std::clamp(opacity, 0.0, 1.0);

    auto texel = [&](int x, int y, double out[4]) {
        if (x < 0 || y < 0 || x >= layer.width || y >= layer.height) {
            out[0] = out[1] = out[2] = out[3] = 0.0;
            return;
        }
        const std::uint8_t* p = layer.pixel(x, y);
        const double a = p[3] / 255.0;
        out[0] = p[0] * a; // premultiplied
        out[1] = p[1] * a;
        out[2] = p[2] * a;
        out[3] = a;
    };

    if (y1 < y0 || x1 < x0) {
        return;
    }
    parallelFor(y1 - y0 + 1, 16, [&](int r0, int r1) {
    for (int y = y0 + r0; y < y0 + r1; ++y) {
        std::uint8_t* dst = canvas.pixel(x0, y);
        for (int x = x0; x <= x1; ++x, dst += 4) {
            // Inverse rotation of the pixel centre into layer coordinates.
            const double dx = x + 0.5 - centerX;
            const double dy = y + 0.5 - centerY;
            const double u = dx * cs + dy * sn + hw - 0.5;
            const double v = -dx * sn + dy * cs + hh - 0.5;
            if (u < -1.0 || v < -1.0 || u > layer.width || v > layer.height) {
                continue;
            }
            const int ix = static_cast<int>(std::floor(u));
            const int iy = static_cast<int>(std::floor(v));
            const double fx = u - ix;
            const double fy = v - iy;
            double c00[4], c10[4], c01[4], c11[4];
            texel(ix, iy, c00);
            texel(ix + 1, iy, c10);
            texel(ix, iy + 1, c01);
            texel(ix + 1, iy + 1, c11);
            double s[4];
            for (int k = 0; k < 4; ++k) {
                s[k] = (c00[k] * (1 - fx) + c10[k] * fx) * (1 - fy) + (c01[k] * (1 - fx) + c11[k] * fx) * fy;
                s[k] *= op;
            }
            if (s[3] <= 0.0) {
                continue;
            }
            const double inv = 1.0 - s[3];
            for (int k = 0; k < 3; ++k) {
                dst[k] = static_cast<std::uint8_t>(std::clamp(std::lround(s[k] + dst[k] * inv), 0L, 255L));
            }
            dst[3] = static_cast<std::uint8_t>(std::clamp(std::lround(255.0 * s[3] + dst[3] * inv), 0L, 255L));
        }
    }
    });
}

} // namespace destiny::render
