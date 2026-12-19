#include "BuiltinEffects.h"
#include "ColorMath.h"
#include "GpuPlans.h"

#include <cmath>

namespace destiny::render::builtin {

namespace {

/// The grid: which cell every column / row belongs to (shared with the GPU plan).
struct Grid {
    int ncx = 0;
    int ncy = 0;
    std::vector<int> colCell;
    std::vector<int> rowCell;
};

Grid gridOf(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    const double size = e.value("size", 20);
    const double cw = std::max(1.0, size * e.value("horizontal", 100) / 100.0 * ctx.scaleX);
    const double ch = std::max(1.0, size * e.value("vertical", 100) / 100.0 * ctx.scaleY);
    // Cells are laid out from the image centre, so the grid stays put when
    // the object grows or shrinks around its centre.
    auto cellOf = [](int i, int n, double c) {
        return static_cast<int>(std::floor((i + 0.5 - n / 2.0) / c));
    };
    Grid g;
    const int cx0 = cellOf(0, w, cw);
    const int cy0 = cellOf(0, h, ch);
    g.ncx = cellOf(w - 1, w, cw) - cx0 + 1;
    g.ncy = cellOf(h - 1, h, ch) - cy0 + 1;
    g.colCell.resize(sz(w));
    for (int x = 0; x < w; ++x) {
        g.colCell[sz(x)] = cellOf(x, w, cw) - cx0;
    }
    g.rowCell.resize(sz(h));
    for (int y = 0; y < h; ++y) {
        g.rowCell[sz(y)] = cellOf(y, h, ch) - cy0;
    }
    return g;
}

void mosaicEffect(EffectedImage& img, const model::Effect& e, const EffectContext& ctx)
{
    RgbaImage& im = img.image;
    const int w = im.width;
    const int h = im.height;
    const Grid grid = gridOf(w, h, e, ctx);
    const int ncx = grid.ncx;
    const int ncy = grid.ncy;
    const std::vector<int>& colCell = grid.colCell;
    const std::vector<int>& rowCell = grid.rowCell;
    // Premultiplied sums per cell: r, g, b, alpha, pixel count.
    std::vector<double> sums(sz(ncx) * sz(ncy) * 5, 0.0);
    std::vector<int> firstRow(sz(ncy) + 1, h);
    for (int y = h - 1; y >= 0; --y) {
        firstRow[sz(rowCell[sz(y)])] = y;
    }
    firstRow[sz(ncy)] = h;
    parallelFor(ncy, 1, [&](int r0, int r1) {
        for (int r = r0; r < r1; ++r) {
            for (int y = firstRow[sz(r)]; y < firstRow[sz(r + 1)]; ++y) {
                const std::uint8_t* p = im.pixel(0, y);
                for (int x = 0; x < w; ++x, p += 4) {
                    double* s = &sums[(sz(r) * sz(ncx) + sz(colCell[sz(x)])) * 5];
                    const double a = p[3];
                    s[0] += p[0] * a;
                    s[1] += p[1] * a;
                    s[2] += p[2] * a;
                    s[3] += a;
                    s[4] += 1.0;
                }
            }
        }
    });
    const double k = e.value("strength", 100) / 100.0;
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? im : RgbaImage();
    parallelFor(h, 16, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* p = im.pixel(0, y);
            for (int x = 0; x < w; ++x, p += 4) {
                const double* s = &sums[(sz(rowCell[sz(y)]) * sz(ncx) + sz(colCell[sz(x)])) * 5];
                const double a = s[3] / s[4];
                double c[3] = {0, 0, 0};
                if (s[3] > 0) {
                    for (int i = 0; i < 3; ++i) {
                        c[i] = s[i] / s[3];
                    }
                }
                if (k >= 1.0) {
                    p[0] = to8(c[0]);
                    p[1] = to8(c[1]);
                    p[2] = to8(c[2]);
                    p[3] = to8(a);
                    continue;
                }
                // Partial strength: blend towards the cell colour (premultiplied).
                const double ao = p[3];
                const double an = ao + (a - ao) * k;
                for (int i = 0; i < 3; ++i) {
                    const double po = p[i] * ao;
                    const double pn = po + (c[i] * a - po) * k;
                    p[i] = an > 0 ? to8(pn / an) : 0;
                }
                p[3] = to8(an);
            }
        }
    });
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool mosaicIdentity(const model::Effect& e)
{
    return e.value("strength", 100) <= 0.0 || fullyMixed(e);
}

} // namespace

std::optional<GpuPlan> gpuMosaic(int w, int h, const model::Effect& e, const EffectContext& ctx)
{
    const Grid grid = gridOf(w, h, e, ctx);
    // Pixel ranges of every cell column / row (cells are contiguous).
    GpuTable rangeX{"rangeX", std::vector<float>(sz(grid.ncx) * 4, 0.0f)};
    GpuTable rangeY{"rangeY", std::vector<float>(sz(grid.ncy) * 4, 0.0f)};
    GpuTable cols{"colCell", std::vector<float>(sz(w) * 4, 0.0f)};
    GpuTable rows{"rowCell", std::vector<float>(sz(h) * 4, 0.0f)};
    for (int x = w - 1; x >= 0; --x) {
        const auto c = sz(grid.colCell[sz(x)]);
        rangeX.rgba[c * 4] = static_cast<float>(x);
        cols.rgba[sz(x) * 4] = static_cast<float>(c);
    }
    for (int x = 0; x < w; ++x) {
        rangeX.rgba[sz(grid.colCell[sz(x)]) * 4 + 1] = static_cast<float>(x + 1);
    }
    for (int y = h - 1; y >= 0; --y) {
        const auto c = sz(grid.rowCell[sz(y)]);
        rangeY.rgba[c * 4] = static_cast<float>(y);
        rows.rgba[sz(y) * 4] = static_cast<float>(c);
    }
    for (int y = 0; y < h; ++y) {
        rangeY.rgba[sz(grid.rowCell[sz(y)]) * 4 + 1] = static_cast<float>(y + 1);
    }
    GpuPass cells;
    cells.width = grid.ncx;
    cells.height = grid.ncy;
    // Average of the cell, premultiplied: (sum colour x alpha, sum alpha) / pixels.
    cells.shader = R"(
uniform sampler2D rangeX;
uniform sampler2D rangeY;
vec4 effect() {
    ivec2 cell = outPixel();
    vec2 rx = texelFetch(rangeX, ivec2(cell.x, 0), 0).xy;
    vec2 ry = texelFetch(rangeY, ivec2(cell.y, 0), 0).xy;
    vec4 s = vec4(0.0);
    for (int y = int(ry.x); y < int(ry.y); ++y)
        for (int x = int(rx.x); x < int(rx.y); ++x)
            s += inputAt(ivec2(x, y));
    return s / ((rx.y - rx.x) * (ry.y - ry.x));
}
)";
    cells.tables = {rangeX, rangeY};
    GpuPass fill;
    fill.width = w;
    fill.height = h;
    fill.shader = R"(
uniform sampler2D colCell;
uniform sampler2D rowCell;
uniform float strength;
vec4 effect() {
    ivec2 at = outPixel();
    ivec2 cell = ivec2(int(texelFetch(colCell, ivec2(at.x, 0), 0).x), int(texelFetch(rowCell, ivec2(at.y, 0), 0).x));
    return mix(inputAt(at), prevAt(cell), strength);
}
)";
    fill.tables = {cols, rows};
    fill.floats.emplace_back("strength", std::vector<float>{static_cast<float>(std::clamp(e.value("strength", 100) / 100.0, 0.0, 1.0))});
    GpuPlan plan;
    plan.passes.push_back(std::move(cells));
    plan.passes.push_back(std::move(fill));
    if (e.value("mix", 0) > 0) {
        plan.passes.push_back(mixPass(w, h, e.value("mix", 0) / 100.0));
    }
    return plan;
}

EffectDefinition defineMosaic()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kMosaic;
    d.info.name = "モザイク";
    d.info.description = "画像を四角いマス目に分け、マスごとの平均の色で塗ります";
    d.info.category = model::EffectCategory::Transform;
    d.info.params = {
        numberParam("size", "モザイクサイズ", 1, 1000, 20, 1, 0, "px", "マス目の大きさ（オブジェクトの拡大率 1 のときの画素）"),
        numberParam("horizontal", "X方向", 1, 400, 100, 1, 0, "%", "マスの横幅（サイズに掛ける割合）"),
        numberParam("vertical", "Y方向", 1, 400, 100, 1, 0, "%", "マスの高さ（サイズに掛ける割合）"),
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%", "マスの色に近づける度合い（100% で完全なモザイク）"),
        mixParam(),
    };
    d.video = makeProcessor(&mosaicEffect, &mosaicIdentity);
    d.gpu = &gpuMosaic;
    return d;
}

} // namespace destiny::render::builtin
