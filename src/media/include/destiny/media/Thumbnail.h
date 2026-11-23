#pragma once

#include "destiny/core/Image.h"
#include "destiny/core/MediaInfo.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace destiny::media {

using RgbaImage = destiny::RgbaImage;

struct ThumbnailResult {
    std::optional<RgbaImage> image; ///< nullopt + empty error: the file has no picture (audio only)
    std::string error;
    bool cancelled = false;
};

/// Decodes a representative frame and scales it to fit maxWidth x maxHeight,
/// preserving the display aspect ratio and applying rotation.
///   - video: a frame at ~10% of the duration (max 5 s in), to avoid black intros
///   - image: the image itself
///   - audio with cover art: the cover art
/// Blocking and thread-safe; call from a worker thread.
[[nodiscard]] ThumbnailResult extractThumbnail(const std::filesystem::path& path, const MediaInfo& info,
                                               int maxWidth, int maxHeight,
                                               const std::atomic<bool>* cancel = nullptr);

/// Size that fits inside the box while keeping the aspect ratio (>= 1x1).
/// Exposed for tests.
struct Size2D {
    int width = 0;
    int height = 0;
};
[[nodiscard]] Size2D fitInside(int srcW, int srcH, int maxW, int maxH) noexcept;

} // namespace destiny::media
