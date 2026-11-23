#include "destiny/model/Backup.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <ctime>
#include <system_error>

namespace destiny::model {

namespace fs = std::filesystem;

namespace {

std::string stemOf(const fs::path& p)
{
    const auto u8 = p.stem().u8string();
    return std::string(u8.begin(), u8.end());
}

fs::path fromUtf8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

/// True for "<stem>_YYYYMMDD-HHMMSS[-n]<ext>".
bool isBackupOf(const fs::path& candidate, const std::string& stem, const fs::path& ext)
{
    if (candidate.extension() != ext) {
        return false;
    }
    const std::string name = stemOf(candidate);
    if (name.size() < stem.size() + 16 || name.compare(0, stem.size() + 1, stem + "_") != 0) {
        return false;
    }
    const std::string stamp = name.substr(stem.size() + 1, 15);
    for (std::size_t i = 0; i < stamp.size(); ++i) {
        const bool ok = i == 8 ? stamp[i] == '-' : (stamp[i] >= '0' && stamp[i] <= '9');
        if (!ok) {
            return false;
        }
    }
    return true;
}

} // namespace

fs::path backupFolderFor(const fs::path& projectFile)
{
    return projectFile.parent_path() / fromUtf8(stemOf(projectFile) + "_backup");
}

std::string backupFileName(const fs::path& projectFile, std::chrono::system_clock::time_point when)
{
    const std::time_t t = std::chrono::system_clock::to_time_t(when);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "%04d%02d%02d-%02d%02d%02d", local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    const auto ext = projectFile.extension().u8string();
    return stemOf(projectFile) + "_" + stamp + std::string(ext.begin(), ext.end());
}

std::vector<fs::path> listBackups(const fs::path& projectFile, const fs::path& folder)
{
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        return out;
    }
    const std::string stem = stemOf(projectFile);
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (entry.is_regular_file(ec) && isBackupOf(entry.path(), stem, projectFile.extension())) {
            out.push_back(entry.path());
        }
    }
    // Newest first: by time stamp, then by the "-n" suffix of saves within the same second.
    const std::size_t stampAt = stem.size() + 1;
    auto key = [&](const fs::path& p) {
        const std::string name = stemOf(p);
        const std::string stamp = name.substr(stampAt, 15);
        int n = 1;
        if (name.size() > stampAt + 16 && name[stampAt + 15] == '-') {
            n = std::atoi(name.c_str() + stampAt + 16);
        }
        return std::pair<std::string, int>(stamp, n);
    };
    std::sort(out.begin(), out.end(), [&](const fs::path& a, const fs::path& b) { return key(a) > key(b); });
    return out;
}

std::string backupBeforeSave(const fs::path& projectFile, const fs::path& folder, int keep,
                             std::chrono::system_clock::time_point now)
{
    std::error_code ec;
    if (keep <= 0 || !fs::is_regular_file(projectFile, ec)) {
        return {};
    }
    fs::create_directories(folder, ec);
    if (ec) {
        return "バックアップのフォルダを作れません：" + ec.message();
    }
    // Two saves within the same second get "-2", "-3", ...
    const std::string name = backupFileName(projectFile, now);
    fs::path target = folder / fromUtf8(name);
    for (int n = 2; fs::exists(target, ec); ++n) {
        const auto ext = projectFile.extension().u8string();
        const std::string base = name.substr(0, name.size() - ext.size());
        target = folder / fromUtf8(base + "-" + std::to_string(n) + std::string(ext.begin(), ext.end()));
    }
    fs::copy_file(projectFile, target, fs::copy_options::none, ec);
    if (ec) {
        return "バックアップを作れません：" + ec.message();
    }
    const auto all = listBackups(projectFile, folder);
    for (std::size_t i = static_cast<std::size_t>(keep); i < all.size(); ++i) {
        fs::remove(all[i], ec); // best effort
    }
    return {};
}

} // namespace destiny::model
