#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "destiny/render/FramePlan.h"
#endif

#include <cstdint>
#include <filesystem>
#include <map>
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
};

} // namespace destiny::ui
