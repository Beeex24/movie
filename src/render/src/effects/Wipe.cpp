#include "BuiltinEffects.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

namespace {

/// Visible part 0..1 at the current time.
double coverage(const model::Effect& e, const EffectContext& ctx)
{
    const bool out = static_cast<int>(e.value("kind", 0)) == 1;
    // In: grows from the clip start. Out: shrinks towards the clip end.
    const double t = out ? ctx.remainingSeconds : ctx.localSeconds;
    return std::clamp(e.value("border", 0) / 100.0 + e.value("speed", 1) * t, 0.0, 1.0);
}

void wipeEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    RgbaImage& im = img.image;
    const int w = im.width;
    const int h = im.height;
    if (w <= 0 || h <= 0) {
        return;
    }
    const double c = coverage(e, ctx);
    const int dir = static_cast<int>(e.value("direction", 0));
    const double feather = e.value("feather", 20) * (dir < 2 ? ctx.scaleX : dir < 4 ? ctx.scaleY
                                                                                   : (ctx.scaleX + ctx.scaleY) / 2.0);
    // Position of every pixel along the wipe (0 = first revealed), and the length of the run.
    const double halfDiag = std::hypot(w / 2.0, h / 2.0);
    double length = 0;
    switch (dir) {
    case 0:
    case 1: length = w; break;
    case 2:
    case 3: length = h; break;
    default: length = halfDiag; break;
    }
    // The edge travels from -feather to length so that 0 % hides and 100 % shows everything.
    const double edge = -feather + (length + feather) * c;
    parallelFor(h, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* p = im.pixel(0, y);
            for (int x = 0; x < w; ++x, p += 4) {
                if (p[3] == 0) {
                    continue;
                }
                double pos = 0;
                switch (dir) {
                case 0: pos = x + 0.5; break;     // left -> right
                case 1: pos = w - x - 0.5; break; // right -> left
                case 2: pos = y + 0.5; break;     // top -> bottom
                case 3: pos = h - y - 0.5; break; // bottom -> top
                default: pos = std::hypot(x + 0.5 - w / 2.0, y + 0.5 - h / 2.0); break; // circle from the centre
                }
                double m = 0;
                if (feather <= 0.0) {
                    m = pos <= edge ? 1.0 : 0.0;
                } else {
                    const double t = std::clamp((edge + feather - pos) / feather, 0.0, 1.0);
                    m = t * t * (3.0 - 2.0 * t);
                }
                p[3] = static_cast<std::uint8_t>(std::lround(p[3] * m));
            }
        }
    });
}

} // namespace

EffectDefinition defineWipe()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kWipe;
    d.info.name = "ワイプ";
    d.info.description = "オブジェクトを端（または中心）から少しずつ表示・消去します。境界はぼかせます";
    d.info.category = model::EffectCategory::Staging;
    d.info.params = {
        choiceParam("direction", "方向", {"左から右", "右から左", "上から下", "下から上", "中心から外へ（円）"}, 0,
                    "表示されていく向き"),
        numberParam("speed", "速度", 0, 20, 1, 0.05, 2, "/秒",
                    "1 秒に進む割合（1 で 1 秒で全体）。0 にすると「境界」の位置で止まります"),
        numberParam("border", "境界", 0, 100, 0, 1, 0, "%", "最初に見えている割合。キーフレームで動かすこともできます"),
        numberParam("feather", "フェザー", 0, 2000, 20, 1, 0, "px", "境界をぼかす幅"),
        choiceParam("kind", "種類", {"表示（ワイプイン）", "消去（ワイプアウト）"}, 0,
                    "表示：オブジェクトの先頭から現れます。消去：オブジェクトの終わりに向けて消えていきます"),
    };
    d.video = makeProcessor(&wipeEffect);
    return d;
}

} // namespace destiny::render::builtin
