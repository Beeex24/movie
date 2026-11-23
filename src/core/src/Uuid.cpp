#include "destiny/core/Uuid.h"

#include <mutex>
#include <random>

namespace destiny {

namespace {

int hexValue(char c) noexcept
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

} // namespace

Uuid Uuid::generate()
{
    // Seeded once from the OS entropy source; guarded for use from worker threads.
    static std::mutex mutex;
    static std::mt19937_64 engine = [] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }();

    Uuid id;
    {
        const std::lock_guard lock(mutex);
        for (std::size_t i = 0; i < 16; i += 8) {
            const std::uint64_t v = engine();
            for (std::size_t j = 0; j < 8; ++j) {
                id.m_bytes[i + j] = static_cast<std::uint8_t>(v >> (j * 8));
            }
        }
    }
    id.m_bytes[6] = static_cast<std::uint8_t>((id.m_bytes[6] & 0x0Fu) | 0x40u); // version 4
    id.m_bytes[8] = static_cast<std::uint8_t>((id.m_bytes[8] & 0x3Fu) | 0x80u); // RFC 4122 variant
    return id;
}

std::optional<Uuid> Uuid::parse(std::string_view text) noexcept
{
    if (text.size() != 36) {
        return std::nullopt;
    }
    Uuid id;
    std::size_t byte = 0;
    for (std::size_t i = 0; i < text.size();) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (text[i] != '-') {
                return std::nullopt;
            }
            ++i;
            continue;
        }
        const int hi = hexValue(text[i]);
        const int lo = hexValue(text[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        id.m_bytes[byte++] = static_cast<std::uint8_t>((hi << 4) | lo);
        i += 2;
    }
    return id;
}

bool Uuid::isNull() const noexcept
{
    for (auto b : m_bytes) {
        if (b != 0) {
            return false;
        }
    }
    return true;
}

std::string Uuid::toString() const
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s;
    s.reserve(36);
    for (std::size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            s.push_back('-');
        }
        s.push_back(kHex[m_bytes[i] >> 4]);
        s.push_back(kHex[m_bytes[i] & 0x0Fu]);
    }
    return s;
}

} // namespace destiny
