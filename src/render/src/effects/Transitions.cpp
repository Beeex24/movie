// シーンチェンジ (transitions): fade through a colour, crossfade, wipe and
// patterned masks. Inputs are premultiplied canvas-sized pictures.

#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

std::uint8_t lerp8(std::uint8_t a, std::uint8_t b, double t)
{
    return static_cast<std::uint8_t>(std::lround(a + (b - a) * t));
}

double ease(double t, bool smooth)
{
    return smooth ? t * t * (3.0 - 2.0 * t) : t;
}

/// Calls fn(x, y, toPixel, fromPixel) for every pixel, in parallel.
template <typename Fn>
void eachPixel(RgbaImage& to, const RgbaImage& from, Fn&& fn)
{
    parallelFor(to.height, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* t = to.pixel(0, y);
            const std::uint8_t* f = from.pixel(0, y);
            for (int x = 0; x < to.width; ++x, t += 4, f += 4) {
                fn(x, y, t, f);
            }
        }
    });
}

class FunctionTransition final : public TransitionProcessor {
public:
    using Fn = void (*)(RgbaImage&, const RgbaImage&, double, const model::Effect&, const TransitionContext&);
    explicit FunctionTransition(Fn fn) : m_fn(fn) {}
    void blend(RgbaImage& to, const RgbaImage& from, double p, const model::Effect& e,
               const TransitionContext& ctx) const override
    {
        if (to.width != from.width || to.height != from.height) {
            return; // the renderer always passes canvas-sized pictures
        }
        m_fn(to, from, std::clamp(p, 0.0, 1.0), e, ctx);
    }

private:
    Fn m_fn;
};

// ---- fade through a colour -------------------------------------------------------------

void fadeThrough(RgbaImage& to, const RgbaImage& from, double p, const model::Effect& e, const TransitionContext&)
{
    const Rgb c = rgbOf(e.value("color", static_cast<double>(0x000000FFu)));
    const double hold = std::clamp(e.value("hold", 0) / 100.0, 0.0, 0.9);
    // First half (minus the hold): from -> colour. Then the colour is held, then colour -> to.
    const double out = (1.0 - hold) / 2.0;
    const bool firstHalf = p < 0.5;
    const double k = firstHalf ? std::min(1.0, p / std::max(1e-9, out))
                               : std::min(1.0, (1.0 - p) / std::max(1e-9, out));
    const std::uint8_t cr = to8(c.r);
    const std::uint8_t cg = to8(c.g);
    const std::uint8_t cb = to8(c.b);
    eachPixel(to, from, [&](int, int, std::uint8_t* t, const std::uint8_t* f) {
        const std::uint8_t* src = firstHalf ? f : t;
        // The colour fills the whole frame (premultiplied, opaque).
        t[0] = lerp8(src[0], cr, k);
        t[1] = lerp8(src[1], cg, k);
        t[2] = lerp8(src[2], cb, k);
        t[3] = lerp8(src[3], 255, k);
    });
}

// ---- crossfade -------------------------------------------------------------------------

void crossfade(RgbaImage& to, const RgbaImage& from, double p, const model::Effect& e, const TransitionContext&)
{
    const double k = ease(p, static_cast<int>(e.value("curve", 0)) == 1);
    eachPixel(to, from, [&](int, int, std::uint8_t* t, const std::uint8_t* f) {
        for (int c = 0; c < 4; ++c) {
            t[c] = lerp8(f[c], t[c], k);
        }
    });
}

// ---- masks -------------------------------------------------------------------------------

/// Shows `to` where the mask value (0..1, order of appearance) is below the
/// progress; `soft` (0..1 of the range) blends the edge.
template <typename MaskFn>
void maskBlend(RgbaImage& to, const RgbaImage& from, double p, double soft, MaskFn&& mask)
{
    soft = std::clamp(soft, 0.0, 1.0);
    // The edge runs from -soft to 1 so that 0 shows `from` and 1 shows `to` completely.
    const double edge = -soft + (1.0 + soft) * p;
    eachPixel(to, from, [&](int x, int y, std::uint8_t* t, const std::uint8_t* f) {
        const double m = mask(x, y);
        double w = 0.0;
        if (soft <= 0.0) {
            w = m < edge || p >= 1.0 ? 1.0 : 0.0;
        } else {
            const double s = std::clamp((edge + soft - m) / soft, 0.0, 1.0);
            w = s * s * (3.0 - 2.0 * s);
        }
        if (w >= 1.0) {
            return;
        }
        for (int c = 0; c < 4; ++c) {
            t[c] = lerp8(f[c], t[c], w);
        }
    });
}

void wipe(RgbaImage& to, const RgbaImage& from, double p, const model::Effect& e, const TransitionContext& ctx)
{
    const int w = to.width;
    const int h = to.height;
    const int dir = static_cast<int>(e.value("direction", 0));
    const double length = dir < 2 ? w : dir < 4 ? h : std::hypot(w / 2.0, h / 2.0);
    const double soft = e.value("feather", 40) * ctx.scale / std::max(1.0, length);
    maskBlend(to, from, p, soft, [&](int x, int y) {
        switch (dir) {
        case 0: return (x + 0.5) / w;
        case 1: return 1.0 - (x + 0.5) / w;
        case 2: return (y + 0.5) / h;
        case 3: return 1.0 - (y + 0.5) / h;
        default: return std::hypot(x + 0.5 - w / 2.0, y + 0.5 - h / 2.0) / length;
        }
    });
}

void patternMask(RgbaImage& to, const RgbaImage& from, double p, const model::Effect& e, const TransitionContext& ctx)
{
    const int w = to.width;
    const int h = to.height;
    const int pattern = static_cast<int>(e.value("pattern", 0));
    const int count = std::max(1, static_cast<int>(e.value("count", 8)));
    const bool reverse = e.value("reverse", 0) >= 0.5;
    const double soft = e.value("softness", 20) / 100.0;
    const double cx = w / 2.0;
    const double cy = h / 2.0;
    const double halfDiag = std::hypot(cx, cy);
    const double block = std::max(w, h) / static_cast<double>(count); // random blocks: square cells
    maskBlend(to, from, p, soft, [&](int x, int y) {
        const double fx = x + 0.5;
        const double fy = y + 0.5;
        double m = 0.0;
        switch (pattern) {
        case 1: // diamond
            m = (std::abs(fx - cx) / cx + std::abs(fy - cy) / cy) / 2.0;
            break;
        case 2: { // horizontal blinds
            const double band = h / static_cast<double>(count);
            m = std::fmod(fy, band) / band;
            break;
        }
        case 3: { // vertical blinds
            const double band = w / static_cast<double>(count);
            m = std::fmod(fx, band) / band;
            break;
        }
        case 4: // diagonal, top-left to bottom-right
            m = (fx / w + fy / h) / 2.0;
            break;
        case 5: { // random blocks: each cell appears at its own moment
            const auto bx = static_cast<std::int64_t>(fx / block);
            const auto by = static_cast<std::int64_t>(fy / block);
            std::uint64_t z = ctx.seed ^ (static_cast<std::uint64_t>(bx) * 0x9E3779B97F4A7C15ull) ^
                              (static_cast<std::uint64_t>(by) * 0xC2B2AE3D27D4EB4Full);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            m = static_cast<double>(z >> 11) / static_cast<double>(1ull << 53);
            break;
        }
        case 6: { // clockwise sweep from 12 o'clock
            double a = std::atan2(fx - cx, -(fy - cy)); // 0 at the top, clockwise positive
            if (a < 0) {
                a += 2.0 * kPi;
            }
            m = a / (2.0 * kPi);
            break;
        }
        default: // circle from the centre
            m = std::hypot(fx - cx, fy - cy) / halfDiag;
            break;
        }
        return reverse ? 1.0 - m : m;
    });
}

EffectDefinition transition(const char* type, const char* name, const char* description, FunctionTransition::Fn fn,
                            std::vector<model::EffectParamInfo> params)
{
    EffectDefinition d;
    d.info.type = type;
    d.info.name = name;
    d.info.description = description;
    d.info.category = model::EffectCategory::Staging;
    d.info.target = model::EffectTarget::Transition;
    for (auto& p : params) {
        p.animatable = false; // a transition has one value per cut
    }
    d.info.params = std::move(params);
    d.transition = std::make_shared<FunctionTransition>(fn);
    return d;
}

} // namespace

std::vector<EffectDefinition> defineTransitions()
{
    std::vector<EffectDefinition> out;
    out.push_back(transition(model::effect_type::kTransitionFade, "フェード（色を経由）",
                             "前の映像が指定した色（既定は黒）に消えてから、次の映像が現れます", &fadeThrough,
                             {colorParam("color", "色", 0x000000FFu, "途中で経由する色"),
                              numberParam("hold", "色のままの時間", 0, 90, 0, 1, 0, "%",
                                          "切り替えの途中で色だけを表示する割合")}));
    out.push_back(transition(model::effect_type::kTransitionCrossfade, "クロスフェード",
                             "前の映像と次の映像を重ねながら、なめらかに入れ替えます", &crossfade,
                             {choiceParam("curve", "変化の仕方", {"一定", "なめらか（始めと終わりをゆっくり）"}, 0,
                                          "入れ替わる速さの変化")}));
    out.push_back(transition(model::effect_type::kTransitionWipe, "ワイプ",
                             "境界線が画面を横切って、次の映像に入れ替わります", &wipe,
                             {choiceParam("direction", "方向", {"左から右", "右から左", "上から下", "下から上", "中心から外へ（円）"},
                                          0, "次の映像が広がっていく向き"),
                              numberParam("feather", "フェザー", 0, 2000, 40, 1, 0, "px", "境界をぼかす幅（プロジェクトの画素）")}));
    out.push_back(transition(model::effect_type::kTransitionMask, "マスク",
                             "模様の形に沿って次の映像に入れ替わります（円・ひし形・ブラインド・ランダムなブロックなど）",
                             &patternMask,
                             {choiceParam("pattern", "模様",
                                          {"円（中心から）", "ひし形", "横ブラインド", "縦ブラインド", "斜め", "ランダムブロック",
                                           "時計回り"},
                                          0, "切り替わっていく形"),
                              intParam("count", "細かさ", 1, 64, 8, "ブラインドの本数・ブロックの数（横方向）"),
                              numberParam("softness", "境界のぼかし", 0, 100, 20, 1, 0, "%", "模様の境目をぼかす度合い"),
                              boolParam("reverse", "逆方向", false, "模様の外側（または後ろ）から切り替えます")}));
    return out;
}

} // namespace destiny::render::builtin
