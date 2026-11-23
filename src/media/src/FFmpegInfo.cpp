#include "destiny/media/FFmpegInfo.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/log.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <atomic>
#include <cstdarg>
#include <cstring>
#include <string_view>

namespace destiny::media {

namespace {

std::string versionString(unsigned v)
{
    return std::to_string(v >> 16) + "." + std::to_string((v >> 8) & 0xFFu) + "." +
           std::to_string(v & 0xFFu);
}

LibraryVersion makeEntry(const char* name, unsigned runtime, unsigned compiled)
{
    return LibraryVersion{name, versionString(runtime), versionString(compiled),
                          (runtime >> 16) == (compiled >> 16)};
}

} // namespace

std::vector<LibraryVersion> ffmpegLibraryVersions()
{
    return {
        makeEntry("avformat", avformat_version(), LIBAVFORMAT_VERSION_INT),
        makeEntry("avcodec", avcodec_version(), LIBAVCODEC_VERSION_INT),
        makeEntry("avutil", avutil_version(), LIBAVUTIL_VERSION_INT),
        makeEntry("swscale", swscale_version(), LIBSWSCALE_VERSION_INT),
        makeEntry("swresample", swresample_version(), LIBSWRESAMPLE_VERSION_INT),
    };
}

bool ffmpegRuntimeIsCompatible()
{
    for (const auto& lib : ffmpegLibraryVersions()) {
        if (!lib.majorMatches) {
            return false;
        }
    }
    return true;
}

std::string ffmpegLicenseText()
{
    const char* text = avutil_license();
    return text ? text : "";
}

FFmpegLicense ffmpegLicense()
{
    const std::string text = ffmpegLicenseText();
    const std::string_view sv = text;
    if (sv.find("nonfree") != std::string_view::npos) {
        return FFmpegLicense::Nonfree;
    }
    if (sv.find("LGPL") != std::string_view::npos) {
        return FFmpegLicense::LGPL;
    }
    if (sv.find("GPL") != std::string_view::npos) {
        return FFmpegLicense::GPL;
    }
    return FFmpegLicense::Unknown;
}

std::string ffmpegConfiguration()
{
    const char* cfg = avformat_configuration();
    return cfg ? cfg : "";
}

const char* toString(FFmpegLicense license) noexcept
{
    switch (license) {
    case FFmpegLicense::LGPL: return "LGPL";
    case FFmpegLicense::GPL: return "GPL";
    case FFmpegLicense::Nonfree: return "nonfree";
    case FFmpegLicense::Unknown: break;
    }
    return "unknown";
}

} // namespace destiny::media

namespace destiny::media {

namespace {
std::atomic<void (*)(int, const char*)> g_logHandler{nullptr};

void ffmpegLogCallback(void* avcl, int level, const char* fmt, va_list vl)
{
    if (level > AV_LOG_WARNING) {
        return; // info / verbose / debug: not interesting for users
    }
    auto* handler = g_logHandler.load();
    if (!handler) {
        return;
    }
    char line[1024];
    int prefix = 1;
    av_log_format_line2(avcl, level, fmt, vl, line, sizeof line, &prefix);
    std::size_t n = std::strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        line[--n] = '\0';
    }
    if (n > 0) {
        handler(level <= AV_LOG_ERROR ? 0 : 1, line);
    }
}
} // namespace

void setFFmpegLogHandler(void (*handler)(int level, const char* message))
{
    g_logHandler = handler;
    av_log_set_callback(handler ? &ffmpegLogCallback : &av_log_default_callback);
}

} // namespace destiny::media
