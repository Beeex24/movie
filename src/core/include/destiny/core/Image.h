#pragma once

#include <cstdint>
#include <vector>

namespace destiny {

/// Tightly packed 8-bit RGBA image, straight (non-premultiplied) alpha,
/// stride = width * 4. Toolkit independent: used by the decoder, the
/// compositor and (wrapped in a QImage) by the UI.
struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;

    RgbaImage() = default;
    /// Allocates width*height pixels filled with the given colour.
    RgbaImage(int w, int h, std::uint8_t r = 0, std::uint8_t g = 0, std::uint8_t b = 0, std::uint8_t a = 255);

    [[nodiscard]] bool empty() const noexcept { return width <= 0 || height <= 0 || pixels.empty(); }
    [[nodiscard]] std::uint8_t* pixel(int x, int y) noexcept
    {
        return pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    }
    [[nodiscard]] const std::uint8_t* pixel(int x, int y) const noexcept
    {
        return pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    }
};

/// Rotates clockwise by 0, 90, 180 or 270 degrees.
[[nodiscard]] RgbaImage rotateImage(const RgbaImage& src, int degreesClockwise);

} // namespace destiny
