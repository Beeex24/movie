#include "destiny/media/SupportedFormats.h"

#include <algorithm>
#include <cctype>

namespace destiny::media {

const std::vector<std::string>& supportedExtensions()
{
    static const std::vector<std::string> exts{
        // video
        "mp4", "m4v", "mov", "mkv", "avi",
        // audio
        "wav", "mp3", "aac", "m4a", "flac",
        // image
        "png", "jpg", "jpeg", "webp",
    };
    return exts;
}

bool hasSupportedExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    if (ext.size() < 2) {
        return false;
    }
    ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto& list = supportedExtensions();
    return std::find(list.begin(), list.end(), ext) != list.end();
}

} // namespace destiny::media
