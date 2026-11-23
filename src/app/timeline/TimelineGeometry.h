#pragma once

#include "destiny/model/Project.h"

#include <cstdint>
#include <optional>

namespace destiny::ui {

/// Maps between timeline coordinates (frames, track indices) and widget
/// pixels. Pure arithmetic so it can be unit tested. Pixel positions are
/// display-only; every edit is expressed in integer frames.
struct TimelineGeometry {
    static constexpr int kRulerHeight = 28;
    static constexpr int kHeaderWidth = 172;
    static constexpr int kVideoTrackHeight = 54;
    static constexpr int kAudioTrackHeight = 42;
    static constexpr double kMinPixelsPerFrame = 0.01;
    static constexpr double kMaxPixelsPerFrame = 40.0;

    double pixelsPerFrame = 4.0;
    double scrollX = 0.0; ///< pixels of timeline scrolled out on the left
    int scrollY = 0;      ///< pixels of tracks scrolled out on the top

    [[nodiscard]] double frameToX(std::int64_t frame) const noexcept;
    /// Frame whose cell contains x (floor). May be negative left of 0.
    [[nodiscard]] std::int64_t xToFrame(double x) const noexcept;
    /// Nearest frame boundary to x (for edges and the playhead).
    [[nodiscard]] std::int64_t xToFrameBoundary(double x) const noexcept;

    [[nodiscard]] static int trackHeight(const model::Track& t) noexcept;
    /// Top y of track i in widget coordinates.
    [[nodiscard]] int trackTop(const model::Timeline& tl, std::size_t index) const noexcept;
    [[nodiscard]] int contentHeight(const model::Timeline& tl) const noexcept;
    [[nodiscard]] std::optional<std::size_t> trackAt(const model::Timeline& tl, int y) const noexcept;

    /// Zooms by `factor` keeping the frame under anchorX at the same place.
    void zoomAround(double factor, double anchorX) noexcept;
    void clampScroll(std::int64_t contentFrames, int viewWidth, const model::Timeline& tl, int viewHeight) noexcept;

    /// Ruler tick spacing (frames) so that labelled ticks are >= minPixels apart.
    [[nodiscard]] std::int64_t majorTickFrames(const FrameRate& rate, double minPixels = 90.0) const noexcept;
};

} // namespace destiny::ui
