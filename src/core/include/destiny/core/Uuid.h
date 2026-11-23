#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace destiny {

/// RFC 4122 version-4 (random) UUID. Used as the stable identity of every
/// project element (assets, clips, tracks, effects ...). Identity never
/// depends on pointers or on list positions, so saving, undo and copy/paste
/// stay simple.
class Uuid {
public:
    /// The nil UUID (all zero). isNull() == true.
    constexpr Uuid() noexcept = default;

    [[nodiscard]] static Uuid generate();
    /// Accepts the canonical 8-4-4-4-12 hex form (case-insensitive).
    [[nodiscard]] static std::optional<Uuid> parse(std::string_view text) noexcept;

    [[nodiscard]] bool isNull() const noexcept;
    /// Lower-case canonical form, e.g. "1b4e28ba-2fa1-41d2-883f-0016d3cca427".
    [[nodiscard]] std::string toString() const;
    [[nodiscard]] const std::array<std::uint8_t, 16>& bytes() const noexcept { return m_bytes; }

    friend constexpr auto operator<=>(const Uuid&, const Uuid&) noexcept = default;

private:
    std::array<std::uint8_t, 16> m_bytes{};
};

} // namespace destiny

template <>
struct std::hash<destiny::Uuid> {
    std::size_t operator()(const destiny::Uuid& id) const noexcept
    {
        std::size_t h = 1469598103934665603ull;
        for (auto b : id.bytes()) {
            h = (h ^ b) * 1099511628211ull;
        }
        return h;
    }
};
