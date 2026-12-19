// RGBずれ and チャンネル分離 (effect phase 6), built on shiftChannels().

#include "ChannelShift.h"
#include "GpuPlans.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

// ---- RGBずれ -----------------------------------------------------------------------------

/// Signs of the shift per channel for each choice of "channels".
constexpr double kPairs[6][3] = {
    {1, 0, -1}, // R and B, opposite ways
    {1, -1, 0}, // R and G
    {0, 1, -1}, // G and B
    {1, 0, 0},  // R only
    {0, 1, 0},  // G only
    {0, 0, 1},  // B only
};

std::array<std::array<double, 2>, 3> rgbShiftOffsets(const model::Effect& e, const EffectContext& ctx)
{
    const int mode = std::clamp(static_cast<int>(e.value("channels", 0)), 0, 5);
    const double k = e.value("strength", 100) / 100.0;
    const double vx = e.value("offset.x", 8) * k * ctx.scaleX;
    const double vy = e.value("offset.y", 0) * k * ctx.scaleY;
    std::array<std::array<double, 2>, 3> off{};
    for (std::size_t c = 0; c < 3; ++c) {
        off[c] = {vx * kPairs[mode][c], vy * kPairs[mode][c]};
    }
    return off;
}

void rgbShiftEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    shiftChannels(img, rgbShiftOffsets(e, ctx), {true, true, true});
}

bool rgbShiftIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || (e.value("offset.x", 8) == 0.0 && e.value("offset.y", 0) == 0.0);
}

// ---- チャンネル分離 ----------------------------------------------------------------------

std::array<std::array<double, 2>, 3> splitOffsets(const model::Effect& e, const EffectContext& ctx)
{
    const double d = e.value("distance", 10) * e.value("strength", 100) / 100.0;
    const bool radial = static_cast<int>(e.value("layout", 0)) == 0;
    const double a0 = e.value("angle", -90) * kPi / 180.0;
    std::array<std::array<double, 2>, 3> off{};
    for (std::size_t c = 0; c < 3; ++c) {
        if (radial) { // three directions 120° apart
            const double a = a0 + static_cast<double>(c) * 2.0 * kPi / 3.0;
            off[c] = {d * std::cos(a) * ctx.scaleX, d * std::sin(a) * ctx.scaleY};
        } else { // in a row along the angle: R before, G in place, B after
            const double s = static_cast<double>(c) - 1.0;
            off[c] = {s * d * std::cos(a0) * ctx.scaleX, s * d * std::sin(a0) * ctx.scaleY};
        }
    }
    return off;
}

std::array<bool, 3> splitPresent(const model::Effect& e)
{
    return {e.value("red", 1) >= 0.5, e.value("green", 1) >= 0.5, e.value("blue", 1) >= 0.5};
}

void channelSplitEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    shiftChannels(img, splitOffsets(e, ctx), splitPresent(e));
}

bool channelSplitIdentity(const model::Effect& e)
{
    const bool all = e.value("red", 1) >= 0.5 && e.value("green", 1) >= 0.5 && e.value("blue", 1) >= 0.5;
    return all && e.value("distance", 10) * e.value("strength", 100) == 0.0;
}

} // namespace

std::optional<GpuPlan> gpuRgbShift(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    return channelShiftPlan(w, h, rgbShiftOffsets(e, ctx), {true, true, true});
}

std::optional<GpuPlan> gpuChannelSplit(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    return channelShiftPlan(w, h, splitOffsets(e, ctx), splitPresent(e));
}

EffectDefinition defineRgbShift()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kRgbShift;
    d.info.name = "RGBずれ";
    d.info.description = "選んだ色のチャンネルを同じ量だけずらします（2 色を選ぶと逆向きにずれます）。グリッチ表現に";
    d.info.category = model::EffectCategory::Staging;
    d.info.params = {
        choiceParam("channels", "RGBチャンネル",
                    {"R と B（逆向き）", "R と G（逆向き）", "G と B（逆向き）", "R のみ", "G のみ", "B のみ"}, 0,
                    "ずらす色。2 色の場合、1 つ目がオフセットの向き、2 つ目が反対向きにずれます"),
        pointParam("offset", "Xオフセット・Yオフセット", -1000, 1000, 8, 0, "ずらす量（オブジェクトの拡大率 1 のときの画素）"),
        numberParam("strength", "強度", 0, 200, 100, 1, 0, "%", "オフセットに掛ける倍率"),
    };
    d.video = makeProcessor(&rgbShiftEffect, &rgbShiftIdentity);
    d.gpu = &gpuRgbShift;
    return d;
}

EffectDefinition defineChannelSplit()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kChannelSplit;
    d.info.name = "チャンネル分離";
    d.info.description = "赤・緑・青のチャンネルを別々の方向へ離して表示します。選ばなかったチャンネルは消えます（1 色だけを取り出すこともできます）";
    d.info.category = model::EffectCategory::Staging;
    d.info.params = {
        choiceParam("layout", "RGB の配置", {"放射状（3 方向）", "一列"}, 0, "放射状：120° ずつ違う向きへ。一列：角度の向きに並べる"),
        boolParam("red", "赤 (R) を表示", true),
        boolParam("green", "緑 (G) を表示", true),
        boolParam("blue", "青 (B) を表示", true),
        numberParam("distance", "オフセット", 0, 2000, 10, 1, 1, "px", "チャンネルを離す距離"),
        numberParam("angle", "角度", -180, 180, -90, 1, 0, "°", "赤のチャンネルの向き（−90° で上）"),
        numberParam("strength", "強度", 0, 200, 100, 1, 0, "%", "オフセットに掛ける倍率"),
    };
    d.video = makeProcessor(&channelSplitEffect, &channelSplitIdentity);
    d.gpu = &gpuChannelSplit;
    return d;
}

} // namespace destiny::render::builtin
