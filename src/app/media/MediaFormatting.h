#pragma once

#include "destiny/core/MediaInfo.h"
#include "destiny/model/MediaLibrary.h"

#include <QString>

#include <cstdint>

namespace destiny::ui {

/// "0:05", "12:34", "1:02:03" (for media durations; timecode is used on the timeline).
[[nodiscard]] QString formatDuration(Time duration);
/// "512 B", "1.5 MB", "2.31 GB"
[[nodiscard]] QString formatFileSize(std::uint64_t bytes);
/// "29.97 fps", "25 fps"
[[nodiscard]] QString formatFrameRate(const FrameRate& rate);
/// One-line summary for the media card: "1920×1080 · 29.97 fps" / "48 kHz · ステレオ".
[[nodiscard]] QString formatSummary(const MediaInfo& info);
/// Multi-line details for the tooltip.
[[nodiscard]] QString formatDetails(const model::MediaAsset& asset);

} // namespace destiny::ui
