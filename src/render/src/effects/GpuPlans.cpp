#include "GpuPlans.h"

#include <algorithm>
#include <cmath>

namespace destiny::render::builtin {

GpuPass colorAdjustPass(int w, int h, const ColorAdjust& adjust)
{
    const ColorAdjustTables t = prepareColorAdjust(adjust);
    GpuPass p;
    p.width = w;
    p.height = h;
    // Like adjustColor: the 8-bit straight value indexes the curves; with an
    // identity matrix the rounded table, otherwise matrix x curve values.
    p.shader = R"(
uniform sampler2D curves;
uniform mat3 m;
uniform int matrixIdentity;
vec4 effect() {
    vec4 p = inputAt(outPixel());
    if (p.a * 255.0 < 0.5) return vec4(0.0);
    ivec3 idx = ivec3(clamp(floor(p.rgb / p.a * 255.0 + 0.5), 0.0, 255.0));
    vec3 c = vec3(texelFetch(curves, ivec2(idx.r, 0), 0).r, texelFetch(curves, ivec2(idx.g, 0), 0).g,
                  texelFetch(curves, ivec2(idx.b, 0), 0).b);
    vec3 o = matrixIdentity == 1 ? c : m * c;
    o = clamp(floor(clamp(o, 0.0, 255.0) + 0.5), 0.0, 255.0) / 255.0;
    return vec4(o * p.a, p.a);
}
)";
    GpuTable curves;
    curves.name = "curves";
    curves.rgba.resize(256 * 4, 0.0f);
    for (std::size_t i = 0; i < 256; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            curves.rgba[i * 4 + c] = static_cast<float>(t.curves[c][i]);
        }
    }
    p.tables.push_back(std::move(curves));
    std::vector<float> m(9);
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            m[c * 3 + r] = static_cast<float>(t.m[r][c]); // column-major
        }
    }
    p.floats.emplace_back("m", std::move(m));
    p.ints.emplace_back("matrixIdentity", std::vector<int>{t.matrixIsIdentity ? 1 : 0});
    return p;
}

GpuPass padPass(int w, int h, int padX, int padY)
{
    GpuPass p;
    p.width = w + 2 * padX;
    p.height = h + 2 * padY;
    p.shader = R"(
uniform ivec2 pad;
vec4 effect() { return inputAt(outPixel() - pad); }
)";
    p.ints.emplace_back("pad", std::vector<int>{padX, padY});
    return p;
}

GpuPass boxPass(int w, int h, int r, bool horizontal, bool clampEdges)
{
    GpuPass p;
    p.width = w;
    p.height = h;
    p.shader = R"(
uniform int r;
uniform ivec2 dir;
uniform int clampEdges;
vec4 effect() {
    ivec2 at = outPixel();
    vec4 s = vec4(0.0);
    for (int k = -r; k <= r; ++k) {
        ivec2 q = at + dir * k;
        s += clampEdges == 1 ? prevClamped(q) : prevAt(q);
    }
    return s / float(2 * r + 1);
}
)";
    p.ints.emplace_back("r", std::vector<int>{r});
    p.ints.emplace_back("dir", horizontal ? std::vector<int>{1, 0} : std::vector<int>{0, 1});
    p.ints.emplace_back("clampEdges", std::vector<int>{clampEdges ? 1 : 0});
    return p;
}

GpuPass mixPass(int w, int h, double amount)
{
    GpuPass p;
    p.width = w;
    p.height = h;
    // Premultiplied lerp, like mixWithOriginal.
    p.shader = R"(
uniform float amount;
vec4 effect() { ivec2 at = outPixel(); return mix(prevAt(at), inputAt(at), amount); }
)";
    p.floats.emplace_back("amount", std::vector<float>{static_cast<float>(std::clamp(amount, 0.0, 1.0))});
    return p;
}

std::optional<GpuPlan> channelShiftPlan(int w, int h, const std::array<std::array<double, 2>, 3>& off,
                                        const std::array<bool, 3>& present)
{
    double maxX = 0.0;
    double maxY = 0.0;
    for (const auto& o : off) {
        maxX = std::max(maxX, std::abs(o[0]));
        maxY = std::max(maxY, std::abs(o[1]));
    }
    const int padX = static_cast<int>(std::ceil(maxX - 1e-9));
    const int padY = static_cast<int>(std::ceil(maxY - 1e-9));
    if (w + 2 * padX > kMaxSide || h + 2 * padY > kMaxSide) {
        return std::nullopt;
    }
    GpuPass p;
    p.width = w + 2 * padX;
    p.height = h + 2 * padY;
    // Each channel and its coverage from its own position; coverage = the
    // largest; colour stays premultiplied by that channel's own coverage.
    p.shader = R"(
uniform vec2 offR;
uniform vec2 offG;
uniform vec2 offB;
uniform ivec3 present;
uniform ivec2 pad;
vec4 effect() {
    vec2 base = vec2(outPixel() - pad) + 0.5;
    vec4 r = present.x == 1 ? inputBilinear(base - offR) : vec4(0.0);
    vec4 g = present.y == 1 ? inputBilinear(base - offG) : vec4(0.0);
    vec4 b = present.z == 1 ? inputBilinear(base - offB) : vec4(0.0);
    return vec4(r.r, g.g, b.b, max(r.a, max(g.a, b.a)));
}
)";
    p.floats.emplace_back("offR", std::vector<float>{static_cast<float>(off[0][0]), static_cast<float>(off[0][1])});
    p.floats.emplace_back("offG", std::vector<float>{static_cast<float>(off[1][0]), static_cast<float>(off[1][1])});
    p.floats.emplace_back("offB", std::vector<float>{static_cast<float>(off[2][0]), static_cast<float>(off[2][1])});
    p.ints.emplace_back("present", std::vector<int>{present[0] ? 1 : 0, present[1] ? 1 : 0, present[2] ? 1 : 0});
    p.ints.emplace_back("pad", std::vector<int>{padX, padY});
    GpuPlan plan;
    plan.passes.push_back(std::move(p));
    return plan;
}

} // namespace destiny::render::builtin
