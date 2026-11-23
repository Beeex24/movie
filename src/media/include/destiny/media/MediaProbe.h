#pragma once

#include "destiny/core/MediaInfo.h"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>

namespace destiny::media {

struct ProbeResult {
    std::optional<MediaInfo> info; ///< set on success
    std::string error;             ///< set on failure (human readable)
    bool cancelled = false;

    [[nodiscard]] bool ok() const noexcept { return info.has_value(); }
};

/// Reads container and stream information. Blocking; call from a worker
/// thread. Thread-safe (no shared state). `cancel` may be null; setting it
/// aborts the probe as soon as FFmpeg checks its interrupt callback.
[[nodiscard]] ProbeResult probeMedia(const std::filesystem::path& path,
                                     const std::atomic<bool>* cancel = nullptr);

} // namespace destiny::media
