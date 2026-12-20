#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "destiny/render/FramePlan.h"
#endif

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace destiny::media {
class VideoDecoder;
}

namespace destiny::ui {

/// Where an object ended up on the canvas (canvas pixels): its centre, the
/// unrotated size and the rotation. Reported with every rendered frame so the
/// preview can draw selection frames and hit-test exactly what was drawn
/// (text size is only known after rasterization).
struct LayerBox {
    Uuid clip;
    double centerX = 0;
    double centerY = 0;
    double width = 0;
    double height = 0;
    double rotation = 0;
    double anchorX = 0; ///< the object's position (before effect offsets), canvas pixels
    double anchorY = 0;
    /// Extended drawing: the picture's corners on screen (top-left,
    /// top-right, bottom-right, bottom-left) replace the rotated box, and
    /// depthScale is canvas pixels per object pixel at the object's position.
    bool projected = false;
    std::array<double, 8> quad{};
    double depthScale = 1.0;
    /// World directions (unit) that move the object right / down on screen
    /// (the camera's axes; X and Y for the default camera).
    std::array<double, 3> screenRight{1, 0, 0};
    std::array<double, 3> screenDown{0, 1, 0};
    /// Extended drawing: how the object was placed and seen (for the gizmo).
    std::optional<render::Placement3D> placement{};
    /// The image each effect received (for handles on it), offsets in the
    /// picture's own axes from the anchor.
    std::vector<render::EffectStage> effectStages{};
    bool null = false; ///< a Null object's marker (nothing is drawn)
};
using LayerBoxes = std::vector<LayerBox>;

using AssetPaths = std::unordered_map<Uuid, std::filesystem::path>;

/// Turns a FramePlan into pixels: decodes pictures (one VideoDecoder per
/// asset, kept open for fast sequential access), rasterizes text, applies
/// effects and composites. Used by the preview thread AND by the exporter,
/// so what is exported is exactly what the preview shows.
///
/// Not thread-safe: one instance per thread. Text rasterization uses Qt's
/// QPainter on QImage, which is allowed outside the GUI thread.
class FrameRenderer {
public:
    FrameRenderer();
    ~FrameRenderer();
    FrameRenderer(const FrameRenderer&) = delete;
    FrameRenderer& operator=(const FrameRenderer&) = delete;

    /// Renders onto an opaque black canvas of plan.width x plan.height.
    [[nodiscard]] RgbaImage render(const render::FramePlan& plan, const AssetPaths& assetPaths,
                                   LayerBoxes* boxes = nullptr);

    /// Max number of decoders kept open (least recently used are closed).
    static constexpr std::size_t kMaxOpenDecoders = 8;

    /// Errors of media that could not be decoded (shown as placeholders),
    /// by file name. The exporter reports these.
    [[nodiscard]] const std::map<std::string, std::string>& mediaErrors() const noexcept { return m_mediaErrors; }

    /// Effect results are kept (least recently used dropped beyond the limit)
    /// and reused when a layer with the same picture, effects and values is
    /// drawn again: other objects being edited, the object only moving,
    /// scrubbing back. A hit skips decoding too. 0 turns the cache off.
    void setEffectCacheLimit(std::size_t bytes);
    [[nodiscard]] std::size_t effectCacheBytes() const noexcept { return m_effectBytes; }
    [[nodiscard]] std::uint64_t effectCacheHits() const noexcept { return m_effectHits; }
    [[nodiscard]] std::uint64_t effectCacheMisses() const noexcept { return m_effectMisses; }
    static constexpr std::size_t kDefaultEffectCacheBytes = 256u * 1024u * 1024u;

private:
    struct DecoderEntry;
    media::VideoDecoder* decoderFor(const Uuid& asset, const std::filesystem::path& path);
    void evict();
    template <typename Make>
    const RgbaImage& cached(const std::string& key, Make&& make);
    const RgbaImage& text(const render::Layer& l);
    const RgbaImage& placeholder(const std::string& name, bool analyzing, int w, int h);

    std::unordered_map<Uuid, std::unique_ptr<DecoderEntry>> m_decoders;
    std::uint64_t m_useCounter = 0;
    std::map<std::string, RgbaImage> m_rasterCache; ///< text / placeholders are identical frame after frame
    std::map<std::string, std::string> m_mediaErrors;

    struct EffectEntry;
    std::vector<std::unique_ptr<EffectEntry>> m_effectCache; ///< small: linear search is fine
    std::size_t m_effectLimit = kDefaultEffectCacheBytes;
    std::size_t m_effectBytes = 0;
    std::uint64_t m_effectHits = 0;
    std::uint64_t m_effectMisses = 0;
    std::uint64_t m_effectClock = 0;
    const render::EffectedImage* findEffected(const render::Layer& layer, const std::filesystem::path& path);
    void storeEffected(const render::Layer& layer, const std::filesystem::path& path, render::EffectedImage image);
    void trimEffectCache();
};

} // namespace destiny::ui
