#pragma once

#include <filesystem>

namespace destiny::model {

/// Key used to decide whether two paths refer to the same file:
/// absolute + lexically normalized, and case-folded on Windows.
/// (Does not resolve symlinks, so it works for missing files too.)
[[nodiscard]] std::filesystem::path pathKey(const std::filesystem::path& path);

[[nodiscard]] bool samePath(const std::filesystem::path& a, const std::filesystem::path& b);

} // namespace destiny::model
