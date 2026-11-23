#include "destiny/model/PathUtil.h"

#include <system_error>

#if defined(_WIN32)
#include <cwctype>
#endif

namespace destiny::model {

std::filesystem::path pathKey(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(path, ec);
    if (ec) {
        abs = path;
    }
    abs = abs.lexically_normal();
#if defined(_WIN32)
    std::wstring s = abs.native();
    for (auto& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return std::filesystem::path(s);
#else
    return abs;
#endif
}

bool samePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return pathKey(a) == pathKey(b);
}

} // namespace destiny::model
