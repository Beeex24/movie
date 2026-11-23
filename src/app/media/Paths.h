#pragma once

#include <QString>

#include <filesystem>
#include <string>

namespace destiny::ui {

/// QString <-> std::filesystem::path without going through the local 8-bit
/// code page (which would break Japanese paths on Windows).
inline std::filesystem::path toFsPath(const QString& s)
{
    return std::filesystem::path(s.toStdU16String());
}

inline QString toQString(const std::filesystem::path& p)
{
    const std::u8string u8 = p.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(u8.data()), static_cast<qsizetype>(u8.size()));
}

inline QString fromUtf8(const std::string& s)
{
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

} // namespace destiny::ui
