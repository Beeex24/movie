// クロマキー and ルミナンスキー: make a colour / a brightness range transparent.

#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

double smoothstep(double e0, double e1, double x)
{
    if (e1 <= e0) {
        return x < e0 ? 0.0 : 1.0;
    }
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// BT.709 Y'CbCr on 0..1 (cb, cr in -0.5..0.5).
struct Ycc {
    double y, cb, cr;
};

Ycc toYcc(double r, double g, double b)
{
    r /= 255.0;
    g /= 255.0;
    b /= 255.0;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    return {y, (b - y) / 1.8556, (r - y) / 1.5748};
}

void fromYcc(const Ycc& c, std::uint8_t* p)
{
    const double r = c.y + 1.5748 * c.cr;
    const double b = c.y + 1.8556 * c.cb;
    const double g = (c.y - 0.2126 * r - 0.0722 * b) / 0.7152;
    p[0] = to8(r * 255.0);
    p[1] = to8(g * 255.0);
    p[2] = to8(b * 255.0);
}

void chromaKeyEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const Rgb key = rgbOf(e.value("color", static_cast<double>(0x00B140FFu)));
    const Ycc k = toYcc(key.r, key.g, key.b);
    const double kLen = std::hypot(k.cb, k.cr);
    const double kdx = kLen > 1e-6 ? k.cb / kLen : 0.0;
    const double kdy = kLen > 1e-6 ? k.cr / kLen : 0.0;
    // Distance in the colour plane (0 .. ~0.7): tolerance 100 % = 0.35.
    const double tol = e.value("tolerance", 25) / 100.0 * 0.35;
    const double soft = e.value("softness", 10) / 100.0 * 0.35;
    const double satMin = e.value("saturation", 10) / 100.0 * 0.3;
    const double spill = e.value("spill", 50) / 100.0;
    const bool invert = e.value("invert", 0) >= 0.5;
    const bool matteView = e.value("view", 0) >= 0.5;
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        Ycc c = toYcc(p[0], p[1], p[2]);
        const double chroma = std::hypot(c.cb, c.cr);
        double a = 1.0;
        if (chroma >= satMin) { // greys and weak colours are never keyed
            a = smoothstep(tol, tol + soft, std::hypot(c.cb - k.cb, c.cr - k.cr));
        }
        if (invert) {
            a = 1.0 - a;
        }
        // Spill suppression: take out the part of the colour that points to the key.
        if (spill > 0 && kLen > 1e-6) {
            const double along = c.cb * kdx + c.cr * kdy;
            if (along > 0) {
                c.cb -= kdx * along * spill;
                c.cr -= kdy * along * spill;
                fromYcc(c, p);
            }
        }
        const double alpha = p[3] * a;
        if (matteView) {
            const std::uint8_t v = to8(alpha);
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        } else {
            p[3] = to8(alpha);
        }
    });
}

bool chromaKeyIdentity(const model::Effect&)
{
    return false;
}

void lumaKeyEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const double level = e.value("level", 128);
    const double soft = e.value("softness", 16);
    const int mode = static_cast<int>(e.value("mode", 0));
    const bool matteView = e.value("view", 0) >= 0.5;
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        const double y = luma709(p[0], p[1], p[2]);
        double a = 1.0;
        switch (mode) {
        case 0: a = smoothstep(level - soft, level + soft, y); break;       // 暗い部分を透過
        case 1: a = 1.0 - smoothstep(level - soft, level + soft, y); break; // 明るい部分を透過
        case 2: a = std::clamp(y / std::max(1.0, level), 0.0, 1.0); break;  // 暗いほど透過（基準輝度で不透明）
        default: a = std::clamp((255.0 - y) / std::max(1.0, 255.0 - level), 0.0, 1.0); break; // 明るいほど透過
        }
        const double alpha = p[3] * a;
        if (matteView) {
            const std::uint8_t v = to8(alpha);
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        } else {
            p[3] = to8(alpha);
        }
    });
}

bool lumaKeyIdentity(const model::Effect&)
{
    return false;
}

} // namespace

EffectDefinition defineChromaKey()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kChromaKey;
    d.info.name = "クロマキー";
    d.info.description = "グリーンバック・ブルーバックなど、指定した色を透明にします。色のにじみ（スピル）も取り除けます";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        colorParam("color", "キーの色", 0x00B140FFu, "透明にする色（背景の色）"),
        numberParam("tolerance", "色の範囲", 0, 100, 25, 1, 0, "%", "キーの色にどれだけ近い色まで透明にするか"),
        numberParam("softness", "境界のなめらかさ", 0, 100, 10, 1, 0, "%", "透明と不透明の間をなめらかにします"),
        numberParam("saturation", "彩度の下限", 0, 100, 10, 1, 0, "%", "これより色の薄い（灰色に近い）部分は透明にしません"),
        numberParam("spill", "色のにじみの除去", 0, 100, 50, 1, 0, "%", "残った部分からキーの色の成分を取り除きます"),
        boolParam("invert", "透過を反転", false),
        boolParam("view", "マットを表示（確認用）", false, "透明度を白黒で表示します。白が残る部分"),
    };
    d.video = makeProcessor(&chromaKeyEffect, &chromaKeyIdentity);
    return d;
}

EffectDefinition defineLumaKey()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kLumaKey;
    d.info.name = "ルミナンスキー";
    d.info.description = "明るさで透明にします（黒地・白地の素材の切り抜きなど）";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        numberParam("level", "基準輝度", 0, 255, 128, 1, 0, ""),
        numberParam("softness", "ぼかし", 0, 255, 16, 1, 0, "", "基準輝度の前後の、透明から不透明へ変わる幅"),
        choiceParam("mode", "透過のしかた",
                    {"暗い部分を透過", "明るい部分を透過", "暗いほど透過（基準輝度で不透明）", "明るいほど透過（基準輝度で不透明）"}, 0),
        boolParam("view", "マットを表示（確認用）", false, "透明度を白黒で表示します。白が残る部分"),
    };
    d.video = makeProcessor(&lumaKeyEffect, &lumaKeyIdentity);
    return d;
}

} // namespace destiny::render::builtin
