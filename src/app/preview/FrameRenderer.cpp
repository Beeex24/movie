#include "FrameRenderer.h"

#include "LayerRasterizer.h"

#include "destiny/media/VideoDecoder.h"

#include <cstdio>

namespace destiny::ui {

struct FrameRenderer::DecoderEntry {
    std::filesystem::path path;
    std::unique_ptr<media::VideoDecoder> decoder;
    std::string error;
    std::uint64_t lastUse = 0;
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
    const std::string key = "T|" + l.text + "|" + s.fontFamily + nums;
    return cached(key, [&] { return rasterizeText(l.text, s, l.textScaleX, l.textScaleY); });
}

const RgbaImage& FrameRenderer::placeholder(const std::string& name, bool analyzing, int w, int h)
{
    const std::string key =
        "P|" + name + "|" + std::to_string(analyzing) + "|" + std::to_string(w) + "x" + std::to_string(h);
    return cached(key, [&] { return rasterizePlaceholder(name, analyzing, w, h); });
}

RgbaImage FrameRenderer::render(const render::FramePlan& plan, const AssetPaths& assetPaths, LayerBoxes* boxes)
{
    RgbaImage canvas(std::max(1, plan.width), std::max(1, plan.height), 0, 0, 0, 255);

    auto draw = [&](const render::Layer& layer, const RgbaImage& img) {
        if (layer.effects.empty()) {
            render::compositeTransformed(canvas, img, layer.centerX, layer.centerY, layer.rotation, layer.opacity);
            if (boxes) {
                boxes->push_back({layer.clip, layer.centerX, layer.centerY, static_cast<double>(img.width),
                                  static_cast<double>(img.height), layer.rotation});
            }
            return;
        }
        const render::EffectedImage fx = render::applyLayerEffects(layer, img);
        const double cx = layer.centerX + fx.offsetX;
        const double cy = layer.centerY + fx.offsetY;
        render::compositeTransformed(canvas, fx.image, cx, cy, layer.rotation, layer.opacity);
        if (boxes) {
            boxes->push_back({layer.clip, cx, cy, static_cast<double>(fx.image.width),
                              static_cast<double>(fx.image.height), layer.rotation});
        }
    };

    for (const render::Layer& layer : plan.layers) {
        switch (layer.kind) {
        case render::LayerKind::Text: draw(layer, text(layer)); break;
        case render::LayerKind::Placeholder:
            draw(layer, placeholder(layer.text, layer.analyzing, layer.rect.width, layer.rect.height));
            break;
        case render::LayerKind::Picture: {
            if (!layer.asset) {
                break;
            }
            const auto path = assetPaths.find(*layer.asset);
            if (path == assetPaths.end()) {
                break;
            }
            media::VideoDecoder* decoder = decoderFor(*layer.asset, path->second);
            std::optional<RgbaImage> picture;
            if (decoder) {
                picture = decoder->frameAt(layer.sourceTime, layer.rect.width, layer.rect.height);
            }
            if (picture) {
                draw(layer, *picture);
            } else {
                draw(layer, placeholder(path->second.filename().string(), false, layer.rect.width, layer.rect.height));
            }
            break;
        }
        }
    }
    return canvas;
}

} // namespace destiny::ui
