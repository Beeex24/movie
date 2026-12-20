#pragma once

#include "destiny/model/Project.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace destiny::model {

/// Project file format (JSON, UTF-8, extension ".destiny").
///
///   {
///     "format": "destiny-project",
///     "formatVersion": 1,
///     "settings": {...}, "assets": [...], "scenes": [...]
///   }
///
/// - formatVersion is bumped on every incompatible change; older files are
///   upgraded step by step by migrate() before parsing.
/// - Times inside the source are integer ticks, timeline positions are
///   integer frames; no floating point is stored.
/// - Asset paths are stored absolute and relative to the project file, so a
///   project folder that was moved or copied as a whole still finds its media.
inline constexpr int kProjectFormatVersion = 15;
inline constexpr const char* kProjectFileExtension = ".destiny";
/// Extension and format id used while the app was called "Kumiki" (0.1-0.6
/// development builds). Still opened; always saved with the current names.
inline constexpr const char* kLegacyProjectFileExtension = ".kumiki";

/// True for ".destiny" and the legacy ".kumiki" (case-insensitive).
bool isProjectFileName(const std::string& fileName);

struct LoadResult {
    std::optional<ProjectData> data;
    std::string error;                 ///< set when data is empty
    std::vector<std::string> warnings; ///< non-fatal problems that were repaired
};

/// Serializes to a JSON string. `projectFile` (may be empty) is used to
/// compute relative asset paths.
[[nodiscard]] std::string serializeProject(const Project& project, const std::filesystem::path& projectFile);

/// Parses and validates. Asset paths are resolved against `projectFile`;
/// statuses are set to Analyzing (file found) or Missing.
[[nodiscard]] LoadResult parseProject(const std::string& json, const std::filesystem::path& projectFile);

/// Writes atomically: a temporary file is written and flushed, then renamed
/// over the target, so a crash never leaves a half-written project.
/// Returns an error message, or empty on success.
[[nodiscard]] std::string saveProjectFile(const Project& project, const std::filesystem::path& file);
[[nodiscard]] LoadResult loadProjectFile(const std::filesystem::path& file);

} // namespace destiny::model
