#include "destiny/render/FramePlan.h"

#include "destiny/model/CameraTargets.h"
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/Parallel.h"
#include "destiny/render/Placement.h"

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

namespace {

struct PlanSetup {
    const Project& project;
    int canvasWidth;
    int canvasHeight;
    double canvasScale;
    int maxSide;
    const Timeline& timeline;
    double fps;
};

/// The layer of `clip` at `frame`; false when there is nothing to draw.
/// `continued`: the clip is drawn past its end (outgoing picture of a
/// transition): fades are evaluated at its last frame and the source time
/// stops at the last frame of the media.
bool buildLayer(const PlanSetup& s, const Clip& clip, std::int64_t frame, bool continued, Layer& layer)
{
    if (!isVisual(clip.kind)) {
        return false; // camera control objects are not drawn
    }
    const auto& st = s.project.settings;
    const FrameRate& rate = st.frameRate;
    const MediaLibrary& lib = s.project.assets();
    const double canvasScale = s.canvasScale;
    // Keyframes, expressions, parent / path (Placement.h).
    const Transform t = worldTransformAt(s.timeline, clip, frame, s.fps);
    layer.clip = clip.id;
    layer.asset = clip.asset;
    layer.centerX = s.canvasWidth / 2.0 + t.x * canvasScale;
    layer.centerY = s.canvasHeight / 2.0 + t.y * canvasScale;
    layer.rotation = t.rotation;
    if (clip.renderMode == RenderMode::Extended) {
        layer.space = defaultPlacement(t, canvasScale, s.canvasWidth, s.canvasHeight);
        layer.rotation = 0.0; // in the placement
    }
    const std::int64_t fadeFrame = continued ? std::min(frame, clip.end() - 1) : frame;
    layer.opacity = std::clamp(t.opacity * fadeFactor(clip, fadeFrame), 0.0, 1.0);
    if (layer.opacity <= 0.0) {
        return false; // fully transparent: nothing to decode
    }
    for (const auto& e : clip.effects) {
        if (e.enabled) {
            const auto local = static_cast<double>(frame - clip.start);
            layer.effects.push_back(expressedEffect(clip, effectAt(e, local), local, s.fps));
        }
    }
    const double fps = rate.rational().toDouble();
    if (!layer.effects.empty()) { // otherwise identical plans stay equal (no re-render)
        layer.effectContext.localSeconds = static_cast<double>(frame - clip.start) / fps;
        layer.effectContext.remainingSeconds = std::max(0.0, static_cast<double>(clip.end() - 1 - frame) / fps);
        layer.effectContext.scaleX = t.scaleX * canvasScale;
        layer.effectContext.scaleY = t.scaleY * canvasScale;
        layer.effectContext.seed = std::hash<Uuid>{}(clip.id);
    }

    layer.blendMode = clip.blendMode;
    if (clip.kind == ClipKind::Text) {
        layer.kind = LayerKind::Text;
        if (clip.textStyle.autoScroll) {
            const std::int64_t local = std::clamp<std::int64_t>(frame - clip.start, 0, clip.duration - 1);
            layer.scrollProgress =
                clip.duration > 1 ? static_cast<double>(local) / static_cast<double>(clip.duration - 1) : 0.0;
        }
        layer.text = clip.text;
        layer.textStyle = resolvedTextStyle(clip.textStyle); // drawn as the decoration says
        layer.textScaleX = t.scaleX * canvasScale;
        layer.textScaleY = t.scaleY * canvasScale;
        layer.rect = centeredRect(layer.centerX, layer.centerY, 0, 0);
        return true;
    }

    if (clip.kind == ClipKind::Custom) {
        layer.kind = LayerKind::Generated;
        const std::int64_t local = std::clamp<std::int64_t>(frame - clip.start, 0, clip.duration - 1);
        if (clip.generator) {
            layer.generator =
                expressedEffect(clip, effectAt(*clip.generator, static_cast<double>(local)), static_cast<double>(local), s.fps);
        }
        GeneratorFrame& g = layer.generatorFrame;
        g.localFrame = local;
        g.duration = clip.duration;
        g.fps = rate.rational().toDouble();
        g.projectWidth = st.width;
        g.projectHeight = st.height;
        g.canvasScale = canvasScale;
        g.canvasWidth = s.canvasWidth;
        g.canvasHeight = s.canvasHeight;
        layer.textScaleX = t.scaleX * canvasScale;
        layer.textScaleY = t.scaleY * canvasScale;
        layer.rect = centeredRect(layer.centerX, layer.centerY, 0, 0);
        layer.effectContext.localSeconds = static_cast<double>(local) / g.fps;
        layer.effectContext.remainingSeconds = static_cast<double>(clip.duration - 1 - local) / g.fps;
        layer.effectContext.seed = std::hash<Uuid>{}(clip.id);
        const EffectInfo* info = clip.generator ? findEffectInfo(clip.generator->type) : nullptr;
        if (info && info->generatorTrail) {
            // Earlier positions: "length" frames back (the generator's value), at most 600.
            const auto back = static_cast<std::int64_t>(
                std::clamp(layer.generator->value("length", 30.0), 1.0, 600.0));
            const Transform now = worldTransformAt(s.timeline, clip, clip.start + local, s.fps);
            for (std::int64_t f = std::max<std::int64_t>(0, local - back); f <= local; ++f) {
                const Transform p = worldTransformAt(s.timeline, clip, clip.start + f, s.fps);
                g.trail.push_back({p.x - now.x, p.y - now.y, p.z - now.z});
            }
        }
        return true;
    }

    const MediaAsset* asset = clip.asset ? lib.find(*clip.asset) : nullptr;
    const bool usable = asset && asset->info && asset->info->video && asset->status == AssetStatus::Ready;
    // Base size: fitted into the project frame, in project pixels.
    Rect base{0, 0, st.width, st.height};
    if (asset && asset->info && asset->info->video) {
        const auto& v = *asset->info->video;
        base = fitRect(v.displayWidth(), v.displayHeight(), st.width, st.height);
    }
    const int w = std::clamp(static_cast<int>(std::lround(base.width * t.scaleX * canvasScale)), 1, s.maxSide);
    const int h = std::clamp(static_cast<int>(std::lround(base.height * t.scaleY * canvasScale)), 1, s.maxSide);
    layer.rect = centeredRect(layer.centerX, layer.centerY, w, h);

    if (!usable) {
        layer.kind = LayerKind::Placeholder;
        layer.text = asset ? asset->displayName() : clip.name;
        layer.analyzing = asset && asset->status == AssetStatus::Analyzing;
        return true;
    }
    layer.kind = LayerKind::Picture;
    if (clip.kind == ClipKind::Video) {
        const auto offset = frameToTime(frame - clip.start, rate).value_or(Time::zero());
        layer.sourceTime = clip.sourceIn.checkedAdd(offset).value_or(clip.sourceIn);
        if (continued && asset->info->duration) {
            // Past the end of the media: hold its last frame.
            const auto oneFrame = frameToTime(1, rate).value_or(Time::zero());
            const auto last = asset->info->duration->checkedSub(oneFrame).value_or(Time::zero());
            if (last < layer.sourceTime) {
                layer.sourceTime = last;
            }
        }
    }
    return true;
}

} // namespace

FramePlan buildFramePlan(const Project& project, std::int64_t frame, int canvasWidth, int canvasHeight)
{
    FramePlan plan;
    plan.frame = frame;
    plan.width = canvasWidth;
    plan.height = canvasHeight;
    const auto& st = project.settings;
    // Preview at reduced resolution: everything is scaled uniformly.
    const double canvasScale = st.width > 0 ? static_cast<double>(canvasWidth) / st.width : 1.0;
    plan.canvasScale = canvasScale;
    // Upper bound for decoded layer sizes (extreme zoom must not exhaust memory).
    const int maxSide = std::max(16384, 4 * std::max(canvasWidth, canvasHeight));
    const double fps = st.frameRate.rational().toDouble();
    const PlanSetup setup{project, canvasWidth, canvasHeight, canvasScale, maxSide, project.mainScene().timeline, fps};
    const auto& tracks = project.mainScene().timeline.tracks;

    // Clips are sorted and never overlap: at most one is active per track.
    auto activeClip = [frame](const Track& track) -> const Clip* {
        if (track.kind != TrackKind::Video || !track.visible) {
            return nullptr;
        }
        const auto it = std::find_if(track.clips.begin(), track.clips.end(),
                                     [frame](const Clip& c) { return c.start <= frame && frame < c.end(); });
        return it == track.clips.end() || !it->enabled ? nullptr : &*it;
    };

    // The camera in charge and what it films (model/CameraTargets: the rules).
    const Timeline& timeline = project.mainScene().timeline;
    const CameraAssignment assignment = cameraAt(timeline, frame);
    std::optional<CameraView> camera;
    if (assignment.camera) {
        const Clip* c = timeline.findClip(*assignment.camera);
        // Animated camera: its values at this frame (the same evaluation when
        // seeking, playing and exporting).
        camera = cameraViewFor(localCameraAt(*c, static_cast<double>(frame - c->start), fps), canvasScale, canvasWidth,
                               canvasHeight);
        plan.camera = assignment.camera;
    }
    auto filmIfTarget = [&](Layer& layer, const Clip& clip, std::size_t trackIndex) {
        if (camera && layer.space && cameraTargetOf(timeline, assignment, trackIndex, clip) == CameraTarget::Filmed) {
            layer.space->view = camera->view;
            layer.space->projection = camera->projection;
        }
        // Generators that draw through the camera themselves (ランダム小物配置):
        // they get the placement, the result is drawn flat over the canvas.
        const EffectInfo* info =
            layer.generator ? findEffectInfo(layer.generator->type) : nullptr;
        if (info && info->generatorCamera && layer.space) {
            layer.generatorFrame.camera = layer.space;
            layer.space.reset();
            layer.centerX = canvasWidth / 2.0;
            layer.centerY = canvasHeight / 2.0;
            layer.rotation = 0.0;
            layer.rect = centeredRect(layer.centerX, layer.centerY, 0, 0);
        }
    };

    // The layer of the nearest video track above (for トラックマット).
    std::optional<std::size_t> previousVideoTrack;
    std::optional<std::size_t> previousLayer; // index in plan.layers, when that track drew one
    for (std::size_t trackIndex = 0; trackIndex < tracks.size(); ++trackIndex) {
        const Track& track = tracks[trackIndex];
        const bool videoTrack = track.kind == TrackKind::Video && track.visible;
        const std::optional<std::size_t> aboveTrack = previousVideoTrack;
        const std::optional<std::size_t> aboveLayer = previousLayer;
        if (videoTrack) {
            previousVideoTrack = trackIndex;
            previousLayer.reset();
        }
        const Clip* active = activeClip(track);
        if (!active) {
            continue;
        }
        const Clip& clip = *active;
        if (clip.kind == ClipKind::Null) {
            // Never drawn: only where it is, for the preview to show and pick it.
            const Transform t = worldTransformAt(timeline, clip, frame, fps);
            plan.nulls.push_back({clip.id, canvasWidth / 2.0 + t.x * canvasScale, canvasHeight / 2.0 + t.y * canvasScale,
                                  t.rotation, t.scaleX * canvasScale, t.scaleY * canvasScale});
            continue;
        }
        // The matte object is not drawn itself (unless kept), whether or not
        // this object draws anything now.
        std::optional<Layer> matteLayer;
        if (clip.trackMatte != TrackMatte::None && aboveTrack && aboveLayer) {
            matteLayer = plan.layers[*aboveLayer];
            if (!clip.matteKeepSource) {
                plan.layers.erase(plan.layers.begin() + static_cast<std::ptrdiff_t>(*aboveLayer));
            }
        }
        Layer layer;
        if (!buildLayer(setup, clip, frame, false, layer)) {
            continue;
        }
        if (clip.trackMatte != TrackMatte::None) {
            layer.matte = clip.trackMatte;
            if (matteLayer) {
                layer.matteSource.push_back(std::move(*matteLayer));
            }
        }
        filmIfTarget(layer, clip, trackIndex);
        // シーンチェンジ at the start of the clip.
        if (clip.transitionIn && findTransitionProcessor(clip.transitionIn->effect.type)) {
            const std::int64_t length = std::min(clip.transitionIn->duration, clip.duration);
            const std::int64_t k = frame - clip.start;
            if (k < length) {
                layer.transition = clip.transitionIn->effect;
                layer.transitionProgress = (static_cast<double>(k) + 0.5) / static_cast<double>(length);
                // The previous clip of the track, if it ends exactly here.
                for (const Clip& prev : track.clips) {
                    if (prev.end() == clip.start && prev.enabled && prev.id != clip.id) {
                        Layer from;
                        if (buildLayer(setup, prev, frame, true, from)) {
                            filmIfTarget(from, prev, trackIndex);
                            layer.transitionFrom.push_back(std::move(from));
                        }
                        break;
                    }
                }
            }
        }
        plan.layers.push_back(std::move(layer));
        if (videoTrack) {
            previousLayer = plan.layers.size() - 1;
        }
    }
    return plan;
}

EffectedImage applyLayerEffectsUnrotated(const Layer& layer, RgbaImage image)
{
    EffectedImage out;
    out.image = std::move(image);
    if (!layer.effects.empty()) {
        applyVideoEffects(out, layer.effects, layer.effectContext);
    }
    return out;
}

void rotateOffset(double rotationDegrees, double* offsetX, double* offsetY)
{
    if (rotationDegrees == 0.0) {
        return;
    }
    const double rad = rotationDegrees * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double ox = *offsetX;
    const double oy = *offsetY;
    *offsetX = ox * cs - oy * sn;
    *offsetY = ox * sn + oy * cs;
}

EffectedImage applyLayerEffects(const Layer& layer, RgbaImage image)
{
    EffectedImage out = applyLayerEffectsUnrotated(layer, std::move(image));
    rotateOffset(layer.rotation, &out.offsetX, &out.offsetY);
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

void applyTrackMatte(RgbaImage& picture, const RgbaImage& matte, model::TrackMatte mode)
{
    using model::TrackMatte;
    if (mode == TrackMatte::None || picture.width != matte.width || picture.height != matte.height) {
        return;
    }
    const bool luma = mode == TrackMatte::Luma || mode == TrackMatte::LumaInverted;
    const bool inverted = mode == TrackMatte::AlphaInverted || mode == TrackMatte::LumaInverted;
    parallelFor(picture.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* d = picture.pixel(0, y);
            const std::uint8_t* m = matte.pixel(0, y);
            for (int x = 0; x < picture.width; ++x, d += 4, m += 4) {
                if (d[3] == 0) {
                    continue;
                }
                double f = luma ? luma709(m[0], m[1], m[2]) / 255.0 : m[3] / 255.0;
                if (inverted) {
                    f = 1.0 - f;
                }
                f = std::clamp(f, 0.0, 1.0);
                for (int k = 0; k < 4; ++k) { // premultiplied: all channels
                    d[k] = static_cast<std::uint8_t>(std::lround(d[k] * f));
                }
            }
        }
    });
}

double autoScrollOffset(double progress, int canvasHeight, int pictureHeight)
{
    const double travel = (static_cast<double>(canvasHeight) + static_cast<double>(pictureHeight)) / 2.0;
    return travel * (1.0 - 2.0 * std::clamp(progress, 0.0, 1.0));
}

namespace {

double lum(const double c[3])
{
    return 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2];
}

/// W3C SetLum with ClipColor: c with luminance l, kept inside 0..1.
void setLum(double c[3], double l)
{
    const double d = l - lum(c);
    for (int k = 0; k < 3; ++k) {
        c[k] += d;
    }
    const double L = lum(c);
    const double n = std::min({c[0], c[1], c[2]});
    const double x = std::max({c[0], c[1], c[2]});
    if (n < 0.0 && L - n > 1e-12) {
        for (int k = 0; k < 3; ++k) {
            c[k] = L + (c[k] - L) * L / (L - n);
        }
    }
    if (x > 1.0 && x - L > 1e-12) {
        for (int k = 0; k < 3; ++k) {
            c[k] = L + (c[k] - L) * (1.0 - L) / (x - L);
        }
    }
}

} // namespace

void blendColor(model::BlendMode mode, double b[3], const double s[3])
{
    using model::BlendMode;
    switch (mode) {
    case BlendMode::Luminosity: { // the object's luminance on the base's colour
        const double l = lum(s);
        setLum(b, l);
        return;
    }
    case BlendMode::Color: { // the object's colour with the base's luminance
        const double l = lum(b);
        for (int k = 0; k < 3; ++k) {
            b[k] = s[k];
        }
        setLum(b, l);
        return;
    }
    default: break;
    }
    for (int k = 0; k < 3; ++k) {
        const double cb = b[k];
        const double cs = s[k];
        double r = cs;
        switch (mode) {
        case BlendMode::Normal: r = cs; break;
        case BlendMode::Add: r = std::min(1.0, cb + cs); break;
        case BlendMode::Subtract: r = std::max(0.0, cb - cs); break;
        case BlendMode::Multiply: r = cb * cs; break;
        case BlendMode::Screen: r = cb + cs - cb * cs; break;
        case BlendMode::Overlay: r = cb < 0.5 ? 2.0 * cb * cs : 1.0 - 2.0 * (1.0 - cb) * (1.0 - cs); break;
        case BlendMode::Lighten: r = std::max(cb, cs); break;
        case BlendMode::Darken: r = std::min(cb, cs); break;
        case BlendMode::LinearBurn: r = std::max(0.0, cb + cs - 1.0); break;
        case BlendMode::LinearLight: r = std::clamp(cb + 2.0 * cs - 1.0, 0.0, 1.0); break;
        case BlendMode::Difference: r = std::abs(cb - cs); break;
        case BlendMode::Luminosity:
        case BlendMode::Color: break; // above
        }
        b[k] = r;
    }
}

void compositeBlended(RgbaImage& canvas, const RgbaImage& picture, model::BlendMode mode)
{
    if (mode == model::BlendMode::Normal) {
        compositePremultiplied(canvas, picture);
        return;
    }
    if (canvas.width != picture.width || canvas.height != picture.height) {
        return;
    }
    parallelFor(canvas.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* d = canvas.pixel(0, y);
            const std::uint8_t* s = picture.pixel(0, y);
            for (int x = 0; x < canvas.width; ++x, d += 4, s += 4) {
                if (s[3] == 0) {
                    continue;
                }
                const double sa = s[3] / 255.0;
                const double da = d[3] / 255.0;
                double cs[3], cb[3];
                for (int k = 0; k < 3; ++k) {
                    cs[k] = std::min(1.0, s[k] / 255.0 / sa); // straight colours
                    cb[k] = da > 0.0 ? std::min(1.0, d[k] / 255.0 / da) : 0.0;
                }
                double mixed[3] = {cb[0], cb[1], cb[2]};
                blendColor(mode, mixed, cs);
                for (int k = 0; k < 3; ++k) {
                    const double v = sa * da * mixed[k] + sa * (1.0 - da) * cs[k] + (1.0 - sa) * da * cb[k];
                    d[k] = static_cast<std::uint8_t>(std::clamp(std::lround(v * 255.0), 0L, 255L));
                }
                d[3] = static_cast<std::uint8_t>(std::clamp(std::lround((sa + da - sa * da) * 255.0), 0L, 255L));
            }
        }
    });
}

void compositePremultiplied(RgbaImage& canvas, const RgbaImage& picture)
{
    if (canvas.width != picture.width || canvas.height != picture.height) {
        return;
    }
    parallelFor(canvas.height, 32, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* d = canvas.pixel(0, y);
            const std::uint8_t* s = picture.pixel(0, y);
            for (int x = 0; x < canvas.width; ++x, d += 4, s += 4) {
                const int a = s[3];
                if (a == 0) {
                    continue;
                }
                const int inv = 255 - a;
                for (int c = 0; c < 3; ++c) {
                    d[c] = static_cast<std::uint8_t>(std::min(255, s[c] + (d[c] * inv + 127) / 255));
                }
                d[3] = static_cast<std::uint8_t>(std::min(255, a + (d[3] * inv + 127) / 255));
            }
        }
    });
}

namespace {
void setDraftLayer(Layer& layer, bool draft)
{
    // No effects (and not generated): plans stay equal.
    layer.effectContext.draft = draft && (!layer.effects.empty() || layer.kind == LayerKind::Generated);
    for (Layer& from : layer.transitionFrom) {
        setDraftLayer(from, draft);
    }
}
} // namespace

void setDraft(FramePlan& plan, bool draft)
{
    for (Layer& layer : plan.layers) {
        setDraftLayer(layer, draft);
    }
}

} // namespace destiny::render
