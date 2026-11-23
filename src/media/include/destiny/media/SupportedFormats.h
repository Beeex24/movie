#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace destiny::media {

/// File extensions (lower-case, without dot) accepted for import.
/// Single source of truth for the import dialog filter and drag & drop.
[[nodiscard]] const std::vector<std::string>& supportedExtensions();

/// Case-insensitive extension check. The actual decodability is decided by
/// probeMedia(); this only filters obviously unrelated files early.
[[nodiscard]] bool hasSupportedExtension(const std::filesystem::path& path);

} // namespace destiny::media
