#include "BuiltinEffects.h"
#include "ChannelShift.h"
#include "ColorMath.h"
#include "GpuPlans.h"

#include <array>
#include <cmath>

namespace destiny::render::builtin {

namespace {

const char* const kOffsetKeys[3] = {"offsetR", "offsetG", "offsetB"};
const char* const kChannelKeys[3] = {"red", "green", "blue"};

/// Offsets in object pixels (strength applied), zero for unselected channels.
std::array<std::array<double, 2>, 3> offsetsOf(const model::Effect& e)
{
    const double k = e.value("strength", 100) / 100.0;
    std::array<std::array<double, 2>, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) {
        if (e.value(kChannelKeys[c], 1) >= 0.5) {
            const std::string key = kOffsetKeys[c];
            out[c] = {e.value(key + ".x") * k, e.value(key + ".y") * k};
        }
    }
    return out;
}

/// Premultiplied channel `c` and alpha of `src` at a fractional position
/// (pixel centres at integer + 0.5 are integer coordinates here),
/// bilinear, transparent outside.
void sampleChannel(const RgbaImage& src, double x, double y, std::size_t c, double& premul, double& alpha)
{
    const double fx0 = std::floor(x);
    const double fy0 = std::floor(y);
    const double fx = x - fx0;
    const double fy = y - fy0;
    const int x0 = static_cast<int>(fx0);
    const int y0 = static_cast<int>(fy0);
    premul = 0.0;
    alpha = 0.0;
    const double w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    const int xs[4] = {x0, x0 + 1, x0, x0 + 1};
    const int ys[4] = {y0, y0, y0 + 1, y0 + 1};
    for (int i = 0; i < 4; ++i) {
        if (w[i] <= 0.0 || xs[i] < 0 || ys[i] < 0 || xs[i] >= src.width || ys[i] >= src.height) {
            continue;
        }
        const std::uint8_t* p = src.pixel(xs[i], ys[i]);
        const double a = p[3] * w[i];
        alpha += a;
        premul += p[c] * a;
    }
}

} // namespace

void shiftChannels(EffectedImage& img, const std::array<std::array<double, 2>, 3>& off, const std::array<bool, 3>& present)
{
    double maxX = 0.0;
    double maxY = 0.0;
    for (const auto& o : off) {
        maxX = std::max(maxX, std::abs(o[0]));
        maxY = std::max(maxY, std::abs(o[1]));
    }
    // Grow evenly on both sides so the centre (the object's position) stays.
    const int padX = static_cast<int>(std::ceil(maxX - 1e-9));
    const int padY = static_cast<int>(std::ceil(maxY - 1e-9));
    const int w = img.image.width + 2 * padX;
    const int h = img.image.height + 2 * padY;
    if (w > kMaxSide || h > kMaxSide) {
        return;
    }
    const RgbaImage& src = img.image;
    RgbaImage out(w, h, 0, 0, 0, 0);
    parallelFor(h, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                double premul[3] = {0, 0, 0};
                double alpha[3] = {0, 0, 0};
                for (std::size_t c = 0; c < 3; ++c) {
                    if (present[c]) { // a removed channel adds neither colour nor coverage
                        sampleChannel(src, x - padX - off[c][0], y - padY - off[c][1], c, premul[c], alpha[c]);
                    }
                }
                const double a = std::max({alpha[0], alpha[1], alpha[2]});
                if (a <= 0.0) {
                    continue;
                }
                std::uint8_t* d = out.pixel(x, y);
                for (std::size_t c = 0; c < 3; ++c) {
                    d[c] = to8(premul[c] / a);
                }
                d[3] = to8(a);
            }
        }
    });
    img.image = std::move(out);
}

namespace {

void colorShiftEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    auto off = offsetsOf(e);
    for (auto& o : off) {
        o[0] *= ctx.scaleX; // object pixels -> image pixels
        o[1] *= ctx.scaleY;
    }
    shiftChannels(img, off, {true, true, true});
}

bool colorShiftIdentity(const model::Effect& e)
{
    for (const auto& o : offsetsOf(e)) {
        if (o[0] != 0.0 || o[1] != 0.0) {
            return false;
        }
    }
    return true;
}

} // namespace

std::optional<GpuPlan> gpuColorShift(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    auto off = offsetsOf(e);
    for (auto& o : off) {
        o[0] *= ctx.scaleX;
        o[1] *= ctx.scaleY;
    }
    return channelShiftPlan(w, h, off, {true, true, true});
}

EffectDefinition defineColorShift()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kColorShift;
    d.info.name = "色ずれ";
    d.info.description = "赤・緑・青のチャンネルを別々の位置にずらします。ずらした分だけ画像が広がります";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        pointParam("offsetR", "赤 (R) のずれ", -500, 500, -6, 0, "赤のチャンネルをずらす量（X・Y、オブジェクトの拡大率 1 のときの画素）"),
        pointParam("offsetG", "緑 (G) のずれ", -500, 500, 0, 0, "緑のチャンネルをずらす量"),
        pointParam("offsetB", "青 (B) のずれ", -500, 500, 6, 0, "青のチャンネルをずらす量"),
        boolParam("red", "赤 (R) をずらす", true),
        boolParam("green", "緑 (G) をずらす", true),
        boolParam("blue", "青 (B) をずらす", true),
        numberParam("strength", "強度", 0, 200, 100, 1, 0, "%", "すべてのずれの量に掛ける倍率"),
    };
    d.video = makeProcessor(&colorShiftEffect, &colorShiftIdentity);
    d.gpu = &gpuColorShift;
    return d;
}

} // namespace destiny::render::builtin
