#include "BuiltinEffects.h"

#include <cmath>
#include <functional>

namespace destiny::render::builtin {

namespace {

/// Reproducible pseudo-random value in -1..1 for (seed, n): the same inputs
/// always give the same value (preview, export, any thread).
double hashUnit(std::uint64_t seed, std::int64_t n)
{
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ull * static_cast<std::uint64_t>(n);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; // splitmix64
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return static_cast<double>(z >> 11) / static_cast<double>(1ull << 52) - 1.0;
}

/// Value noise at `cycles`: smooth (eased between values) or held per step.
double noise(std::uint64_t seed, double cycles, bool steps)
{
    const double f = std::floor(cycles);
    const auto n = static_cast<std::int64_t>(f);
    const double a = hashUnit(seed, n);
    if (steps) {
        return a;
    }
    const double b = hashUnit(seed, n + 1);
    const double t = cycles - f;
    const double s = t * t * (3.0 - 2.0 * t);
    return a + (b - a) * s;
}

/// Offset of one axis in -1..1.
double axisValue(const model::Effect& e, const EffectContext& ctx, int axis)
{
    const double freq = e.value("frequency", 10);
    const bool steps = static_cast<int>(e.value("mode", 0)) == 1;
    const double r = e.value("randomness", 100) / 100.0;
    // The y axis is a quarter turn behind the x axis: regular shaking goes round in an ellipse.
    const double cycles = freq * ctx.localSeconds + e.value("phase", 0) / 360.0 + (axis == 1 ? 0.25 : 0.0);
    double regular = 0.0;
    if (r < 1.0) {
        if (steps) {
            regular = (static_cast<std::int64_t>(std::floor(cycles * 2.0)) % 2 == 0) ? 1.0 : -1.0; // back and forth
        } else {
            regular = std::sin(2.0 * kPi * cycles);
        }
    }
    double random = 0.0;
    if (r > 0.0) {
        // Per object, per effect, per axis: two shaking objects do not move together.
        const std::uint64_t effectHash = std::hash<Uuid>{}(e.id);
        const std::uint64_t axisSalt = axis == 0 ? std::uint64_t{0xD1B54A32D192ED03u} : std::uint64_t{0x8CB92BA72F3D8DD7u};
        const std::uint64_t seed = ctx.seed ^ (effectHash * std::uint64_t{0x9E3779B97F4A7C15u}) ^ axisSalt;
        random = noise(seed, freq * ctx.localSeconds + e.value("phase", 0) / 360.0, steps);
    }
    return (1.0 - r) * regular + r * random;
}

void vibrateEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double k = e.value("strength", 100) / 100.0;
    img.offsetX += e.value("amplitudeX", 10) * k * axisValue(e, ctx, 0) * ctx.scaleX;
    img.offsetY += e.value("amplitudeY", 10) * k * axisValue(e, ctx, 1) * ctx.scaleY;
}

bool vibrateIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || (e.value("amplitudeX", 10) == 0.0 && e.value("amplitudeY", 10) == 0.0);
}

} // namespace

EffectDefinition defineVibrate()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kVibrate;
    d.info.name = "振動";
    d.info.description = "オブジェクトを時間とともに揺らします。ランダムな揺れも、同じ時刻なら毎回同じ動きになります（書き出しとプレビューで一致）";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        numberParam("amplitudeX", "X方向振幅", 0, 2000, 10, 1, 1, "px", "横に揺れる最大の距離"),
        numberParam("amplitudeY", "Y方向振幅", 0, 2000, 10, 1, 1, "px", "縦に揺れる最大の距離"),
        numberParam("frequency", "周波数", 0, 60, 10, 0.5, 1, "Hz", "1 秒あたりの揺れの回数"),
        numberParam("phase", "位相", -360, 360, 0, 1, 0, "°", "揺れの始まりをずらします"),
        choiceParam("mode", "振動方式", {"なめらか", "段階的（カクカク）"}, 0,
                    "なめらか：位置が連続して変わります。段階的：決まった間隔で位置が飛びます"),
        numberParam("strength", "強度", 0, 200, 100, 1, 0, "%", "振幅に掛ける倍率"),
        numberParam("randomness", "ランダム性", 0, 100, 100, 1, 0, "%",
                    "0%：規則的な往復（X と Y で 1/4 周ずれた楕円の動き）。100%：不規則な揺れ（シード値から作るので再現できます）"),
    };
    d.video = makeProcessor(&vibrateEffect, &vibrateIdentity);
    return d;
}

} // namespace destiny::render::builtin
