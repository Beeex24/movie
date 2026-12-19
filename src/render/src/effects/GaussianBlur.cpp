#include "BuiltinEffects.h"
#include "GpuPlans.h"

#include <algorithm>

namespace destiny::render::builtin {

namespace {

constexpr int kPassesForQuality[3] = {1, 3, 5}; // 速い / 標準 / 高い

void radii(const model::Effect& e, double& rx, double& ry)
{
    const double r = e.value("radius", 0);
    rx = r * e.value("horizontal", 100) / 100.0;
    ry = r * e.value("vertical", 100) / 100.0;
}

void blurEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    double rx = 0;
    double ry = 0;
    radii(e, rx, ry);
    const bool fixed = e.value("fixedSize", 0) >= 0.5;
    const int q = std::clamp(static_cast<int>(e.value("quality", 1)), 0, 2);
    int padX = 0;
    int padY = 0;
    // Light preview: at most two box passes (still smooth, a third faster).
    const int passes = ctx.draft ? std::min(2, kPassesForQuality[q]) : kPassesForQuality[q];
    blurImage(img.image, rx * ctx.scaleX, ry * ctx.scaleY, !fixed, &padX, &padY, passes);
    (void)padX; // growing on both sides keeps the centre where it was
    (void)padY;
}

bool blurIdentity(const model::Effect& e)
{
    double rx = 0;
    double ry = 0;
    radii(e, rx, ry);
    return rx < 0.5 && ry < 0.5 && e.value("fixedSize", 0) >= 0.5;
}

} // namespace

std::optional<GpuPlan> gpuGaussianBlur(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    // The same steps as blurImage: grow (transparent) or keep the size with
    // edges extended, then the box passes along x, then along y.
    double rx = 0;
    double ry = 0;
    radii(e, rx, ry);
    const bool fixed = e.value("fixedSize", 0) >= 0.5;
    const int q = std::clamp(static_cast<int>(e.value("quality", 1)), 0, 2);
    const int passes = ctx.draft ? std::min(2, kPassesForQuality[q]) : kPassesForQuality[q];
    const auto bx = boxRadiiForBlur(rx * ctx.scaleX, passes);
    const auto by = boxRadiiForBlur(ry * ctx.scaleY, passes);
    int padX = 0;
    int padY = 0;
    if (!fixed) {
        for (int r : bx) {
            padX += r;
        }
        for (int r : by) {
            padY += r;
        }
    }
    const int ow = w + 2 * padX;
    const int oh = h + 2 * padY;
    if (ow > kMaxSide || oh > kMaxSide) {
        return std::nullopt;
    }
    GpuPlan plan;
    plan.passes.push_back(padPass(w, h, padX, padY));
    for (int r : bx) {
        if (r > 0) {
            plan.passes.push_back(boxPass(ow, oh, r, true, fixed));
        }
    }
    for (int r : by) {
        if (r > 0) {
            plan.passes.push_back(boxPass(ow, oh, r, false, fixed));
        }
    }
    return plan;
}

EffectDefinition defineGaussianBlur()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kBlur;
    d.info.name = "ぼかし";
    d.info.description = "ガウスぼかし（箱型フィルタの繰り返しによる近似）。縦横の強さを別々に変えられます。縁が黒ずまないように処理します";
    d.info.category = model::EffectCategory::Blur;
    // Parameters added in 0.13.0 are appended with values that give the old result.
    d.info.params = {
        numberParam("radius", "強度（範囲）", 0, 500, 10, 1, 1, "px", "ぼかしが届く距離（オブジェクトの拡大率 1 のときの画素）"),
        boolParam("fixedSize", "サイズを固定", false,
                  "エッジ処理。オフ：ぼかした分だけ画像が広がります。オン：大きさを変えず、端の色を延長します"),
        numberParam("horizontal", "X方向", 0, 200, 100, 1, 0, "%", "横方向のぼかしの強さ（強度に掛ける割合）"),
        numberParam("vertical", "Y方向", 0, 200, 100, 1, 0, "%", "縦方向のぼかしの強さ（強度に掛ける割合）"),
        choiceParam("quality", "品質", {"速い", "標準", "高い"}, 1,
                    "速い：箱型 1 回（四角っぽいぼかし）。標準：3 回。高い：5 回（よりなめらか、少し遅い）"),
    };
    d.video = makeProcessor(&blurEffect, &blurIdentity);
    d.gpu = &gpuGaussianBlur;
    return d;
}

} // namespace destiny::render::builtin
