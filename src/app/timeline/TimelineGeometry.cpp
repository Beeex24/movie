#include "TimelineGeometry.h"

#include <algorithm>
#include <cmath>

namespace destiny::ui {

double TimelineGeometry::frameToX(std::int64_t frame) const noexcept
{
    return kHeaderWidth + static_cast<double>(frame) * pixelsPerFrame - scrollX;
}

std::int64_t TimelineGeometry::xToFrame(double x) const noexcept
{
    return static_cast<std::int64_t>(std::floor((x - kHeaderWidth + scrollX) / pixelsPerFrame));
}

std::int64_t TimelineGeometry::xToFrameBoundary(double x) const noexcept
{
    return static_cast<std::int64_t>(std::llround((x - kHeaderWidth + scrollX) / pixelsPerFrame));
}

int TimelineGeometry::trackHeight(const model::Track& t) noexcept
{
    return t.kind == model::TrackKind::Video ? kVideoTrackHeight : kAudioTrackHeight;
}

int TimelineGeometry::trackTop(const model::Timeline& tl, std::size_t index) const noexcept
{
    int y = kRulerHeight - scrollY;
    for (std::size_t i = 0; i < index && i < tl.tracks.size(); ++i) {
        y += trackHeight(tl.tracks[i]);
    }
    return y;
}

int TimelineGeometry::contentHeight(const model::Timeline& tl) const noexcept
{
    int h = 0;
    for (const auto& t : tl.tracks) {
        h += trackHeight(t);
    }
    return h;
}

std::optional<std::size_t> TimelineGeometry::trackAt(const model::Timeline& tl, int y) const noexcept
{
    if (y < kRulerHeight) {
        return std::nullopt;
    }
    int top = kRulerHeight - scrollY;
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        const int h = trackHeight(tl.tracks[i]);
        if (y >= top && y < top + h) {
            return i;
        }
        top += h;
    }
    return std::nullopt;
}

void TimelineGeometry::zoomAround(double factor, double anchorX) noexcept
{
    const double anchorFrame = (anchorX - kHeaderWidth + scrollX) / pixelsPerFrame;
    pixelsPerFrame = std::clamp(pixelsPerFrame * factor, kMinPixelsPerFrame, kMaxPixelsPerFrame);
    scrollX = std::max(0.0, anchorFrame * pixelsPerFrame - (anchorX - kHeaderWidth));
}

void TimelineGeometry::clampScroll(std::int64_t contentFrames, int viewWidth, const model::Timeline& tl,
                                   int viewHeight) noexcept
{
    const double laneWidth = std::max(1, viewWidth - kHeaderWidth);
    const double maxX = std::max(0.0, static_cast<double>(contentFrames) * pixelsPerFrame - laneWidth * 0.5);
    scrollX = std::clamp(scrollX, 0.0, maxX);
    const int maxY = std::max(0, contentHeight(tl) - (viewHeight - kRulerHeight));
    scrollY = std::clamp(scrollY, 0, maxY);
}

std::int64_t TimelineGeometry::majorTickFrames(const FrameRate& rate, double minPixels) const noexcept
{
    const std::int64_t fps = rate.nominalFps();
    // Frame steps first, then whole-second steps.
    const std::int64_t frameSteps[] = {1, 2, 5, 10};
    for (auto s : frameSteps) {
        if (s < fps && static_cast<double>(s) * pixelsPerFrame >= minPixels) {
            return s;
        }
    }
    const std::int64_t secondSteps[] = {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600};
    for (auto s : secondSteps) {
        if (static_cast<double>(s * fps) * pixelsPerFrame >= minPixels) {
            return s * fps;
        }
    }
    return 3600 * fps;
}

} // namespace destiny::ui
