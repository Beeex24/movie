#include "FrameRenderer.h"

#include "custom/CustomObjects.h"

#include "LayerRasterizer.h"

#include "destiny/media/VideoDecoder.h"
#include "destiny/render/EffectDefinition.h"

#include <algorithm>
#include <functional>
#include <cstdio>

namespace destiny::ui {

struct FrameRenderer::DecoderEntry {
    std::filesystem::path path;
    std::unique_ptr<media::VideoDecoder> decoder;
    std::string error;
    std::uint64_t lastUse = 0;
};

/// Everything that decides an effected layer image (not where it is drawn).
struct FrameRenderer::EffectEntry {
    render::LayerKind kind = render::LayerKind::Picture;
    std::optional<Uuid> asset;
    std::filesystem::path path;
    Time sourceTime;
    int width = 0;
    int height = 0;
    std::string text;
    model::TextStyle textStyle;
    double textScaleX = 1.0;
    double textScaleY = 1.0;
    bool analyzing = false;
    std::vector<model::Effect> effects;
    render::EffectContext context;
    std::optional<model::Effect> generator;
    render::GeneratorFrame generatorFrame;

    render::EffectedImage image;
    std::size_t bytes = 0;
    std::uint64_t lastUse = 0;

    [[nodiscard]] bool matches(const render::Layer& l, const std::filesystem::path& p) const
    {
        return kind == l.kind && asset == l.asset && path == p && sourceTime == l.sourceTime &&
               width == l.rect.width && height == l.rect.height && text == l.text && textStyle == l.textStyle &&
               textScaleX == l.textScaleX && textScaleY == l.textScaleY && analyzing == l.analyzing &&
               context == l.effectContext && effects == l.effects && generator == l.generator &&
               generatorFrame == l.generatorFrame;
    }
};

FrameRenderer::FrameRenderer() = default;
FrameRenderer::~FrameRenderer() = default;

media::VideoDecoder* FrameRenderer::decoderFor(const Uuid& asset, const std::filesystem::path& path)
{
    auto& slot = m_decoders[asset];
    if (!slot) {
        slot = std::make_unique<DecoderEntry>();
    }
    DecoderEntry& e = *slot;
    e.lastUse = ++m_useCounter;
    if (e.path != path || (!e.decoder && e.error.empty())) {
        e.path = path;
        e.error.clear();
        e.decoder = media::VideoDecoder::open(path, &e.error);
        if (!e.decoder) {
            m_mediaErrors[path.filename().string()] = e.error;
        }
    }
    media::VideoDecoder* result = e.decoder.get();
    evict();
    return result;
}

void FrameRenderer::evict()
{
    while (m_decoders.size() > kMaxOpenDecoders) {
        auto oldest = m_decoders.begin();
        for (auto it = m_decoders.begin(); it != m_decoders.end(); ++it) {
            if (it->second->lastUse < oldest->second->lastUse) {
                oldest = it;
            }
        }
        m_decoders.erase(oldest);
    }
}

template <typename Make>
const RgbaImage& FrameRenderer::cached(const std::string& key, Make&& make)
{
    auto it = m_rasterCache.find(key);
    if (it == m_rasterCache.end()) {
        if (m_rasterCache.size() > 64) {
            m_rasterCache.clear();
        }
        it = m_rasterCache.emplace(key, make()).first;
    }
    return it->second;
}

const RgbaImage& FrameRenderer::text(const render::Layer& l)
{
    const auto& s = l.textStyle;
    char nums[512];
    std::snprintf(nums, sizeof nums, "|%g|%d|%d|%08x|%d|%g|%g|%d|%08x|%g|%d|%08x|%g|%g|%g|%d|%08x|%g|%g|%g",
                  s.fontSize, s.bold, s.italic, s.color, static_cast<int>(s.align), s.lineSpacing, s.letterSpacing,
                  s.outline, s.outlineColor, s.outlineWidth, s.shadow, s.shadowColor, s.shadowOffsetX,
                  s.shadowOffsetY, s.shadowBlur, s.background, s.backgroundColor, s.backgroundPadding, l.textScaleX,
                  l.textScaleY);
    const std::string key = "T|" + l.text + "|" + s.fontFamily + nums + (s.fill ? "|f" : "|h");
    return cached(key, [&] { return rasterizeText(l.text, s, l.textScaleX, l.textScaleY); });
}

const RgbaImage& FrameRenderer::placeholder(const std::string& name, bool analyzing, int w, int h)
{
    const std::string key =
        "P|" + name + "|" + std::to_string(analyzing) + "|" + std::to_string(w) + "x" + std::to_string(h);
    return cached(key, [&] { return rasterizePlaceholder(name, analyzing, w, h); });
}

void FrameRenderer::setEffectCacheLimit(std::size_t bytes)
{
    m_effectLimit = bytes;
    trimEffectCache();
}

const render::EffectedImage* FrameRenderer::findEffected(const render::Layer& layer, const std::filesystem::path& path)
{
    for (auto& e : m_effectCache) {
        if (e->matches(layer, path)) {
            e->lastUse = ++m_effectClock;
            ++m_effectHits;
            return &e->image;
        }
    }
    ++m_effectMisses;
    return nullptr;
}

void FrameRenderer::storeEffected(const render::Layer& layer, const std::filesystem::path& path,
                                  render::EffectedImage image)
{
    const std::size_t bytes = image.image.pixels.size() + sizeof(EffectEntry);
    if (m_effectLimit == 0 || bytes > m_effectLimit / 4) {
        return; // off, or one picture would push most others out
    }
    auto e = std::make_unique<EffectEntry>();
    e->kind = layer.kind;
    e->asset = layer.asset;
    e->path = path;
    e->sourceTime = layer.sourceTime;
    e->width = layer.rect.width;
    e->height = layer.rect.height;
    e->text = layer.text;
    e->textStyle = layer.textStyle;
    e->textScaleX = layer.textScaleX;
    e->textScaleY = layer.textScaleY;
    e->analyzing = layer.analyzing;
    e->effects = layer.effects;
    e->context = layer.effectContext;
    e->generator = layer.generator;
    e->generatorFrame = layer.generatorFrame;
    e->image = std::move(image);
    e->bytes = bytes;
    e->lastUse = ++m_effectClock;
    m_effectBytes += bytes;
    m_effectCache.push_back(std::move(e));
    trimEffectCache();
}

void FrameRenderer::trimEffectCache()
{
    while (!m_effectCache.empty() && m_effectBytes > m_effectLimit) {
        auto oldest = std::min_element(m_effectCache.begin(), m_effectCache.end(),
                                       [](const auto& a, const auto& b) { return a->lastUse < b->lastUse; });
        m_effectBytes -= (*oldest)->bytes;
        m_effectCache.erase(oldest);
    }
    // Keep the search short as well (many tiny entries).
    while (m_effectCache.size() > 256) {
        auto oldest = std::min_element(m_effectCache.begin(), m_effectCache.end(),
                                       [](const auto& a, const auto& b) { return a->lastUse < b->lastUse; });
        m_effectBytes -= (*oldest)->bytes;
        m_effectCache.erase(oldest);
    }
}

RgbaImage FrameRenderer::render(const render::FramePlan& plan, const AssetPaths& assetPaths, LayerBoxes* boxes)
{
    const int cw = std::max(1, plan.width);
    const int ch = std::max(1, plan.height);
    RgbaImage canvas(cw, ch, 0, 0, 0, 255);

    // The picture of a layer before effects (decoded, rasterized or a placeholder).
    auto imageOf = [&](const render::Layer& layer) -> std::optional<RgbaImage> {
        switch (layer.kind) {
        case render::LayerKind::Text: return text(layer);
        case render::LayerKind::Generated: return generateLayer(layer);
        case render::LayerKind::Placeholder:
            return placeholder(layer.text, layer.analyzing, layer.rect.width, layer.rect.height);
        case render::LayerKind::Picture: {
            if (!layer.asset) {
                return std::nullopt;
            }
            const auto path = assetPaths.find(*layer.asset);
            if (path == assetPaths.end()) {
                return std::nullopt;
            }
            media::VideoDecoder* decoder = decoderFor(*layer.asset, path->second);
            std::optional<RgbaImage> picture;
            if (decoder) {
                picture = decoder->frameAt(layer.sourceTime, layer.rect.width, layer.rect.height);
            }
            if (!picture) {
                picture = placeholder(path->second.filename().string(), false, layer.rect.width, layer.rect.height);
            }
            return picture;
        }
        }
        return std::nullopt;
    };

    // Effects, then compositing onto `target`. The canvas is opaque; the
    // transition buffers start transparent and stay premultiplied (the
    // compositing below is "over" in premultiplied form).
    auto pathOf = [&](const render::Layer& layer) -> std::filesystem::path {
        if (layer.kind == render::LayerKind::Picture && layer.asset) {
            const auto it = assetPaths.find(*layer.asset);
            if (it != assetPaths.end()) {
                return it->second;
            }
        }
        return {};
    };

    // Where an extended layer's picture ended up on screen (none when a
    // corner is behind the camera).
    auto projectedBox = [](const render::Layer& layer, const RgbaImage& img, double ox, double oy)
        -> std::optional<LayerBox> {
        const auto quad = render::projectedQuad(*layer.space, img.width, img.height, ox, oy);
        if (!quad) {
            return std::nullopt;
        }
        LayerBox b{layer.clip, layer.centerX, layer.centerY, static_cast<double>(img.width),
                   static_cast<double>(img.height), 0.0, layer.centerX, layer.centerY};
        b.projected = true;
        b.quad = *quad;
        b.depthScale = render::depthScale(*layer.space);
        // World directions of screen right / down (the camera's axes).
        const render::Mat4& v = layer.space->view;
        b.screenRight = {v.at(0, 0), v.at(0, 1), v.at(0, 2)};
        b.screenDown = {v.at(1, 0), v.at(1, 1), v.at(1, 2)};
        b.placement = *layer.space;
        return b;
    };

    // Composites a picture whose centre is offset by (ox, oy) in the
    // picture's own axes, and reports where it went.
    // Effect stages of the picture being placed (set by withPicture).
    const std::vector<render::EffectStage>* stagesNow = nullptr;
    auto put = [&](RgbaImage& target, const render::Layer& layer, const RgbaImage& img, double ox, double oy,
                   LayerBoxes* bx) {
        if (layer.space) {
            render::compositeProjected(target, img, *layer.space, ox, oy, layer.opacity);
            if (bx) {
                if (auto b = projectedBox(layer, img, ox, oy)) {
                    bx->push_back(*b);
                }
            }
            return;
        }
        render::rotateOffset(layer.rotation, &ox, &oy);
        const double cx = layer.centerX + ox;
        const double cy = layer.centerY + oy;
        render::compositeTransformed(target, img, cx, cy, layer.rotation, layer.opacity);
        if (bx) {
            bx->push_back({layer.clip, cx, cy, static_cast<double>(img.width), static_cast<double>(img.height),
                           layer.rotation, layer.centerX, layer.centerY});
            if (stagesNow) {
                bx->back().effectStages = *stagesNow;
            }
        }
    };

    // Calls use(picture, movable, offsetX, offsetY) with the layer's picture
    // after its effects (offset in the picture's own axes); nothing when it
    // has none. `movable` is the same picture when it is a temporary the
    // caller may take, null when it belongs to the effect cache.
    auto withPicture = [&](const render::Layer& layer,
                           const std::function<void(const RgbaImage&, RgbaImage*, double, double)>& place) {
        // 自動スクロール: the text moves through the frame along its own vertical axis.
        auto use = [&](const RgbaImage& img, RgbaImage* movable, double ox, double oy) {
            if (layer.scrollProgress) {
                oy += render::autoScrollOffset(*layer.scrollProgress, ch, img.height);
            }
            place(img, movable, ox, oy);
        };
        if (!layer.effects.empty()) {
            // Effects are the expensive part: reuse an identical earlier result.
            const std::filesystem::path path = pathOf(layer);
            const render::EffectedImage* hit = findEffected(layer, path);
            render::EffectedImage fresh;
            if (!hit) {
                const auto img = imageOf(layer);
                if (!img) {
                    return;
                }
                // Cached with the offset in the picture's axes: the rotation
                // and the 3D placement are not part of the cache key.
                fresh = render::applyLayerEffectsUnrotated(layer, *img);
            }
            const render::EffectedImage& fx = hit ? *hit : fresh;
            stagesNow = &fx.stages;
            use(fx.image, nullptr, fx.offsetX, fx.offsetY);
            stagesNow = nullptr;
            if (!hit) {
                storeEffected(layer, path, std::move(fresh));
            }
            return;
        }
        if (auto img = imageOf(layer)) {
            use(*img, &*img, 0.0, 0.0);
        }
    };

    auto draw = [&](RgbaImage& target, const render::Layer& layer, LayerBoxes* bx) {
        withPicture(layer,
                    [&](const RgbaImage& img, RgbaImage*, double ox, double oy) { put(target, layer, img, ox, oy, bx); });
    };

    // Consecutive extended layers share one 3D space: drawn together so that
    // nearer planes hide farther ones (docs/CAMERA.md, "深度処理").
    auto drawGroup = [&](std::size_t first, std::size_t last) {
        struct Picture {
            const render::Layer* layer;
            RgbaImage image;
            double ox;
            double oy;
        };
        std::vector<Picture> pictures;
        pictures.reserve(last - first);
        for (std::size_t i = first; i < last; ++i) {
            const render::Layer& layer = plan.layers[i];
            withPicture(layer, [&](const RgbaImage& img, RgbaImage* movable, double ox, double oy) {
                // Cached pictures are copied: later layers may evict them from the cache.
                pictures.push_back({&layer, movable ? std::move(*movable) : img, ox, oy});
            });
        }
        std::vector<render::ScenePlane> planes;
        planes.reserve(pictures.size());
        for (const Picture& p : pictures) {
            planes.push_back({&p.image, *p.layer->space, p.ox, p.oy, p.layer->opacity});
        }
        // Boxes in drawing order (back to front): the preview picks the last hit, the nearest.
        for (std::size_t i : render::compositeScene(canvas, planes)) {
            if (boxes) {
                const Picture& p = pictures[i];
                if (auto b = projectedBox(*p.layer, p.image, p.ox, p.oy)) {
                    boxes->push_back(*b);
                }
            }
        }
    };

    auto plainExtended = [&](const render::Layer& layer) {
        // Layers with a 合成モード are combined with what is below them one by
        // one, so they are not part of a depth-sorted group.
        return layer.space && layer.blendMode == model::BlendMode::Normal && layer.matte == model::TrackMatte::None &&
               !(layer.transition && render::findTransitionProcessor(layer.transition->type));
    };

    for (std::size_t index = 0; index < plan.layers.size(); ++index) {
        const render::Layer& layer = plan.layers[index];
        if (plainExtended(layer)) {
            std::size_t end = index + 1;
            // One 3D space = the same camera.
            auto sameCamera = [&](const render::Layer& a, const render::Layer& b) {
                return a.space->view == b.space->view && a.space->projection == b.space->projection;
            };
            while (end < plan.layers.size() && plainExtended(plan.layers[end]) &&
                   sameCamera(layer, plan.layers[end])) {
                ++end;
            }
            if (end - index > 1) {
                drawGroup(index, end);
                index = end - 1;
                continue;
            }
        }
        const render::TransitionProcessor* transition =
            layer.transition ? render::findTransitionProcessor(layer.transition->type) : nullptr;
        const bool matted = layer.matte != model::TrackMatte::None;
        // トラックマット: the matte object on its own transparent picture.
        auto matte = [&](RgbaImage& picture) {
            if (!matted) {
                return;
            }
            RgbaImage source(cw, ch, 0, 0, 0, 0);
            for (const render::Layer& m : layer.matteSource) {
                draw(source, m, nullptr);
            }
            render::applyTrackMatte(picture, source, layer.matte);
        };
        if (!transition && layer.blendMode == model::BlendMode::Normal && !matted) {
            draw(canvas, layer, boxes);
            continue;
        }
        if (!transition) {
            // 合成モード / トラックマット: the object on its own transparent picture, then combined.
            RgbaImage picture(cw, ch, 0, 0, 0, 0);
            draw(picture, layer, boxes);
            matte(picture);
            render::compositeBlended(canvas, picture, layer.blendMode);
            continue;
        }
        // シーンチェンジ: the incoming and the outgoing picture on their own
        // (transparent) canvases, mixed, then drawn over what is below.
        RgbaImage to(cw, ch, 0, 0, 0, 0);
        RgbaImage from(cw, ch, 0, 0, 0, 0);
        draw(to, layer, boxes);
        for (const render::Layer& previous : layer.transitionFrom) {
            draw(from, previous, nullptr);
        }
        render::TransitionContext ctx;
        ctx.scale = plan.canvasScale;
        ctx.seed = std::hash<Uuid>{}(layer.clip);
        transition->blend(to, from, layer.transitionProgress, *layer.transition, ctx);
        matte(to);
        render::compositeBlended(canvas, to, layer.blendMode);
    }
    // Null objects: nothing to draw, a box to show and pick (on top).
    if (boxes) {
        constexpr double kNullSize = 100.0; // project pixels at scale 1
        for (const render::NullMarker& n : plan.nulls) {
            LayerBox b{n.clip, n.centerX, n.centerY, kNullSize * n.scaleX, kNullSize * n.scaleY, n.rotation,
                       n.centerX, n.centerY};
            b.null = true;
            boxes->push_back(std::move(b));
        }
    }
    return canvas;
}

} // namespace destiny::ui
