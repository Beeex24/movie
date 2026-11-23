#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace destiny::model {

/// Folder for backups of a project file: "<folder of the file>/<stem>_backup".
[[nodiscard]] std::filesystem::path backupFolderFor(const std::filesystem::path& projectFile);

/// Backup file name: "<stem>_YYYYMMDD-HHMMSS<ext>" (local time).
[[nodiscard]] std::string backupFileName(const std::filesystem::path& projectFile,
                                         std::chrono::system_clock::time_point when);

/// Backups of `projectFile` in `folder`, newest first (by name = by time).
[[nodiscard]] std::vector<std::filesystem::path> listBackups(const std::filesystem::path& projectFile,
                                                             const std::filesystem::path& folder);

/// Called before overwriting `projectFile`: copies the current file (if it
/// exists) into `folder` and deletes the oldest backups beyond `keep`.
/// keep <= 0 disables backups. Returns an error message or empty. A failed
/// backup must not stop the save itself; the caller only reports it.
[[nodiscard]] std::string backupBeforeSave(const std::filesystem::path& projectFile,
                                           const std::filesystem::path& folder, int keep,
                                           std::chrono::system_clock::time_point now);

} // namespace destiny::model
