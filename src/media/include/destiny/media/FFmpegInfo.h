#pragma once

#include <string>
#include <vector>

namespace destiny::media {

struct LibraryVersion {
    std::string name;        ///< "avcodec"
    std::string runtime;     ///< version of the DLL/.so actually loaded
    std::string compiledFor; ///< version of the headers we were built with
    bool majorMatches = false;
};

enum class FFmpegLicense {
    LGPL,    ///< distributable with a proprietary app (dynamic linking)
    GPL,     ///< whole app would have to be GPL — must not ship
    Nonfree, ///< not redistributable at all — must not ship
    Unknown,
};

/// Versions of every FFmpeg library the app links against.
[[nodiscard]] std::vector<LibraryVersion> ffmpegLibraryVersions();

/// True if every runtime library's major version matches the headers.
/// A mismatch means the wrong DLLs are on the search path (ABI break).
[[nodiscard]] bool ffmpegRuntimeIsCompatible();

/// License of the *runtime* FFmpeg build as reported by avutil_license().
[[nodiscard]] FFmpegLicense ffmpegLicense();
[[nodiscard]] std::string ffmpegLicenseText();

/// ./configure flags of the runtime build (for the About dialog / bug reports).
[[nodiscard]] std::string ffmpegConfiguration();

[[nodiscard]] const char* toString(FFmpegLicense license) noexcept;

} // namespace destiny::media

namespace destiny::media {

/// Receives FFmpeg's own log messages (warnings and errors only) instead of
/// stderr. level: 0 = error, 1 = warning. Thread-safe to call once at start-up;
/// the handler may be called from any thread.
void setFFmpegLogHandler(void (*handler)(int level, const char* message));

} // namespace destiny::media
