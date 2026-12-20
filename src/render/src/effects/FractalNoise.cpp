// フラクタルノイズ: a procedural noise texture drawn on the object.

#include "BuiltinEffects.h"
#include "ColorMath.h"
#include "WarpCommon.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

double scaleOf(double s)
{
    return s > 0 ? s : 1.0;
}

/// Noise value 0..1 at a point, per the fractal and noise types.
struct NoiseSettings {
    int fractal = 0; // 基本 / 乱気流 / 鋭い乱気流
    int noise = 2;   // ブロック / 線形 / なめらか
    double octaves = 6;
    double gain = 0.7;       // サブ影響
    double lacunarity = 1.8; // 1 / サブスケール
    double z = 0;
    std::uint64_t seed = 0;
};

double baseNoise(const NoiseSettings& s, double x, double y, double z, std::uint64_t seed)
{
    switch (s.noise) {
    case 0: return valueNoise3(x, y, z, seed, false);
    case 1: return valueNoise3(x, y, z, seed, true);
    default: return std::clamp(gradientNoise3(x, y, z, seed) * 1.4, -1.0, 1.0);
    }
}

double fractalValue(const NoiseSettings& s, double x, double y)
{
    double sum = 0, amp = 1, norm = 0, z = s.z;
    const int full = static_cast<int>(std::floor(s.octaves));
    const double frac = s.octaves - full;
    for (int o = 0; o < full + (frac > 1e-6 ? 1 : 0); ++o) {
        const double weight = (o < full ? 1.0 : frac) * amp;
        const double n = baseNoise(s, x, y, z, s.seed + static_cast<std::uint64_t>(o) * std::uint64_t{0x632BE5AB});
        double v;
        switch (s.fractal) {
        case 1: v = std::abs(n); break;                         // 乱気流: 0..1, dark creases
        case 2: v = (1 - std::abs(n)) * (1 - std::abs(n)); break; // 鋭い乱気流: bright ridges
        default: v = n * 0.5 + 0.5; break;                      // 基本
        }
        sum += weight * v;
        norm += weight;
        amp *= s.gain;
        // Each finer octave is also turned a little, so the lattice never lines
        // up (except ブロック, whose squares stay upright).
        const double turn = s.noise == 0 ? 0.0 : 0.5;
        const double c = std::sqrt(1 - turn * turn);
        const double nx = x * c - y * turn, ny = x * turn + y * c;
        x = nx * s.lacunarity + 17.3;
        y = ny * s.lacunarity - 9.1;
        z = z * 1.25 + 3.7;
    }
    if (norm <= 0) {
        return 0.5;
    }
    double t = sum / norm;
    if (s.fractal == 1) {
        t = std::clamp(t * 1.8, 0.0, 1.0);
    } else if (s.fractal == 2) {
        t = std::clamp((t - 0.25) * 1.6, 0.0, 1.0);
    }
    return t;
}

double blendChannel(int mode, double base, double n)
{
    switch (mode) {
    case 1: return base * n;                       // 乗算
    case 2: return 1 - (1 - base) * (1 - n);       // スクリーン
    case 3: return base < 0.5 ? 2 * base * n : 1 - 2 * (1 - base) * (1 - n); // オーバーレイ
    case 4: return std::min(1.0, base + n);        // 加算
    default: return n;                             // なし（置き換え）
    }
}

void fractalNoiseEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    const double sx = scaleOf(ctx.scaleX), sy = scaleOf(ctx.scaleY);
    NoiseSettings s;
    s.fractal = static_cast<int>(e.value("fractalType", 0));
    s.noise = static_cast<int>(e.value("noiseType", 2));
    s.octaves = std::clamp(e.value("complexity", 6), 1.0, 20.0);
    if (ctx.draft) {
        s.octaves = std::max(1.0, std::ceil(s.octaves / 2));
    }
    s.gain = std::clamp(e.value("subInfluence", 70) / 100.0, 0.0, 1.0);
    s.lacunarity = 1.0 / std::clamp(e.value("subScale", 56) / 100.0, 0.1, 0.95);
    s.z = (e.value("evolution", 0) + e.value("evolutionSpeed", 0) * ctx.localSeconds) / 360.0;
    s.seed = ctx.seed ^ (static_cast<std::uint64_t>(e.value("seed", 0)) * 0xD1B54A32D192ED03ull);
    const double size = std::max(1.0, e.value("size", 100));
    const double aspect = std::max(0.01, e.value("aspect", 100) / 100.0);
    const double rot = e.value("rotation", 0) * kPi / 180.0;
    const double cs = std::cos(rot), sn = std::sin(rot);
    const double offX = e.value("offset.x"), offY = e.value("offset.y");
    const double contrast = e.value("contrast", 100) / 100.0;
    const double brightness = e.value("brightness", 0) / 100.0;
    const bool invert = e.value("invert", 0) >= 0.5;
    const int blend = static_cast<int>(e.value("blend", 0));
    const double opacity = std::clamp(e.value("opacity", 100) / 100.0, 0.0, 1.0);
    const Rgb dark = rgbOf(e.value("colorDark", static_cast<double>(0x000000FFu)));
    const Rgb light = rgbOf(e.value("colorBright", static_cast<double>(0xFFFFFFFFu)));
    const double cx = img.image.width / 2.0, cy = img.image.height / 2.0;
    parallelFor(img.image.height, 4, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* p = img.image.pixel(0, y);
            for (int x = 0; x < img.image.width; ++x, p += 4) {
                if (p[3] == 0) {
                    continue;
                }
                // Object pixels from the picture's centre, then the noise's own frame.
                const double ux = (x + 0.5 - cx) / sx - offX, uy = (y + 0.5 - cy) / sy - offY;
                const double nx = (ux * cs + uy * sn) / (size * aspect), ny = (-ux * sn + uy * cs) / size;
                double t = fractalValue(s, nx, ny);
                t = std::clamp((t - 0.5) * contrast + 0.5 + brightness, 0.0, 1.0);
                if (invert) {
                    t = 1 - t;
                }
                if (blend == 5) { // 透明度に適用
                    p[3] = to8(p[3] * (1 - opacity + opacity * t));
                    continue;
                }
                const double n[3] = {(dark.r + (light.r - dark.r) * t) / 255.0, (dark.g + (light.g - dark.g) * t) / 255.0,
                                     (dark.b + (light.b - dark.b) * t) / 255.0};
                for (int c = 0; c < 3; ++c) {
                    const double base = p[c] / 255.0;
                    const double v = blendChannel(blend, base, n[c]);
                    p[c] = to8((base + (v - base) * opacity) * 255.0);
                }
            }
        }
    });
}

bool fractalNoiseIdentity(const model::Effect& e)
{
    return e.value("opacity", 100) <= 0.0;
}

} // namespace

EffectDefinition defineFractalNoise()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kFractalNoise;
    d.info.name = "フラクタルノイズ";
    d.info.description = "雲・煙・霧・炎・水面・岩肌などの模様を、細かさの違うノイズを重ねて描きます（オブジェクトの形の中に）。"
                         "展開を動かすと模様がうごめきます。図形に掛けると背景に使えます";
    d.info.category = model::EffectCategory::Texture;
    d.info.params = {
        choiceParam("fractalType", "フラクタルの種類", {"基本", "乱気流", "鋭い乱気流"}, 0),
        choiceParam("noiseType", "ノイズの種類", {"ブロック", "線形", "なめらか"}, 2),
        numberParam("contrast", "コントラスト", 0, 1000, 100, 1, 0, "%"),
        numberParam("brightness", "明るさ", -200, 200, 0, 1, 0, "%"),
        boolParam("invert", "反転", false),
        numberParam("size", "大きさ", 2, 10000, 100, 1, 0, "px", "いちばん大きな模様の大きさ"),
        numberParam("aspect", "横の伸び", 10, 1000, 100, 1, 0, "%", "100% より大きいと横長の模様"),
        numberParam("rotation", "回転", -3600, 3600, 0, 1, 0, "°"),
        pointParam("offset", "オフセット", -100000, 100000, 0, 0, "模様の位置をずらします（キーフレームで流れます）"),
        numberParam("complexity", "複雑度", 1, 20, 6, 0.1, 1, {}, "細かい模様を重ねる段数"),
        numberParam("subInfluence", "サブ影響", 0, 100, 70, 1, 0, "%", "細かい段の強さ"),
        numberParam("subScale", "サブスケール", 10, 95, 56, 1, 0, "%", "次の段の大きさ"),
        numberParam("evolution", "展開", -36000, 36000, 0, 1, 0, "°", "模様の形の変化（キーフレームで動かします）"),
        numberParam("evolutionSpeed", "展開の速さ", -3600, 3600, 0, 1, 0, "°/秒", "時間とともに自動で展開します"),
        colorParam("colorDark", "暗い部分の色", 0x000000FFu),
        colorParam("colorBright", "明るい部分の色", 0xFFFFFFFFu),
        choiceParam("blend", "元の絵との合成", {"なし（置き換え）", "乗算", "スクリーン", "オーバーレイ", "加算", "透明度に適用"}, 0),
        numberParam("opacity", "不透明度", 0, 100, 100, 1, 0, "%"),
        intParam("seed", "乱数シード", 0, 99999, 0),
    };
    d.video = makeProcessor(&fractalNoiseEffect, &fractalNoiseIdentity);
    return d;
}

} // namespace destiny::render::builtin
