#include "destiny/core/MediaInfo.h"

#include "destiny/core/MulDiv.h"

namespace destiny {

namespace {

bool isQuarterTurn(int rotation) noexcept
{
    return rotation == 90 || rotation == 270;
}

int stretchedWidth(const VideoStreamInfo& v) noexcept
{
    const Rational& sar = v.sampleAspectRatio;
    if (sar.num() <= 0 || sar == *Rational::create(1, 1)) {
        return v.width;
    }
    const auto w = mulDiv(v.width, sar.num(), sar.den(), Rounding::Nearest);
    if (!w || *w <= 0 || *w > 1'000'000) {
        return v.width;
    }
    return static_cast<int>(*w);
}

} // namespace

int VideoStreamInfo::displayWidth() const noexcept
{
    return isQuarterTurn(rotationDegrees) ? height : stretchedWidth(*this);
}

int VideoStreamInfo::displayHeight() const noexcept
{
    return isQuarterTurn(rotationDegrees) ? stretchedWidth(*this) : height;
}

} // namespace destiny
