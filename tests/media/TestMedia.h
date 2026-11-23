#pragma once

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace destiny::test {

/// Path of a generated test file (see GenerateTestMedia.cmake).
inline std::filesystem::path mediaPath(const std::string& utf8Name)
{
    return std::filesystem::path(DESTINY_TEST_MEDIA_DIR) /
           std::filesystem::path(std::u8string(utf8Name.begin(), utf8Name.end()));
}

} // namespace destiny::test

/// Skips the current test when the file could not be generated on this
/// machine (e.g. the local FFmpeg lacks an encoder).
#define DESTINY_REQUIRE_MEDIA(path)                                                                            \
    do {                                                                                                      \
        if (!std::filesystem::exists(path)) {                                                                 \
            SKIP("test media not available: " << (path).string());                                            \
        }                                                                                                     \
    } while (false)
