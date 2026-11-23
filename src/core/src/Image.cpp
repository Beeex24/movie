#include "destiny/core/Image.h"

#include <cstring>

namespace destiny {

RgbaImage::RgbaImage(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a)
    : width(w), height(h)
{
    if (w <= 0 || h <= 0) {
        width = height = 0;
        return;
    }
    const std::size_t total = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4;
    if (r == g && g == b && b == a) {
        pixels.assign(total, r); // one byte value: a plain memset
        return;
    }
    pixels.resize(total);
    const std::uint32_t pattern = static_cast<std::uint32_t>(r) | (static_cast<std::uint32_t>(g) << 8) |
                                  (static_cast<std::uint32_t>(b) << 16) | (static_cast<std::uint32_t>(a) << 24);
    std::uint8_t* p = pixels.data();
    for (std::size_t i = 0; i < total; i += 4) {
        std::memcpy(p + i, &pattern, 4); // little endian on every supported target
    }
}

RgbaImage rotateImage(const RgbaImage& src, int degreesClockwise)
{
    if (degreesClockwise != 90 && degreesClockwise != 180 && degreesClockwise != 270) {
        return src;
    }
    RgbaImage dst;
    const bool quarter = degreesClockwise != 180;
    dst.width = quarter ? src.height : src.width;
    dst.height = quarter ? src.width : src.height;
    dst.pixels.resize(src.pixels.size());
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            int dx = 0;
            int dy = 0;
            switch (degreesClockwise) {
            case 90: dx = src.height - 1 - y; dy = x; break;
            case 180: dx = src.width - 1 - x; dy = src.height - 1 - y; break;
            default: dx = y; dy = src.width - 1 - x; break; // 270
            }
            std::memcpy(dst.pixel(dx, dy), src.pixel(x, y), 4);
        }
    }
    return dst;
}

} // namespace destiny
