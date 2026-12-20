// トーンカーブ, レベル補正 and LUT (.cube files).

#include "BuiltinEffects.h"
#include "ColorMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>

namespace destiny::render::builtin {

namespace {

// ---- トーンカーブ -----------------------------------------------------------------------

void toneCurveEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    std::array<std::array<std::uint8_t, 256>, 3> lut{};
    const auto master = model::curveTable(model::parseCurvePoints(e.textValue("master", model::kIdentityCurve)));
    const char* keys[3] = {"red", "green", "blue"};
    for (int c = 0; c < 3; ++c) {
        const auto own = model::curveTable(model::parseCurvePoints(e.textValue(keys[c], model::kIdentityCurve)));
        for (int v = 0; v < 256; ++v) {
            // The channel's own curve after the RGB curve.
            const double m = master[static_cast<std::size_t>(v)];
            const double lo = std::floor(m), t = m - lo;
            const auto i0 = static_cast<std::size_t>(lo), i1 = std::min<std::size_t>(255, i0 + 1);
            lut[static_cast<std::size_t>(c)][static_cast<std::size_t>(v)] = to8(own[i0] + (own[i1] - own[i0]) * t);
        }
    }
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        p[0] = lut[0][p[0]];
        p[1] = lut[1][p[1]];
        p[2] = lut[2][p[2]];
    });
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool toneCurveIdentity(const model::Effect& e)
{
    for (const char* k : {"master", "red", "green", "blue"}) {
        const auto t = model::curveTable(model::parseCurvePoints(e.textValue(k, model::kIdentityCurve)));
        for (int v = 0; v < 256; ++v) {
            if (std::abs(t[static_cast<std::size_t>(v)] - v) > 0.25) {
                return fullyMixed(e);
            }
        }
    }
    return true;
}

// ---- レベル補正 -------------------------------------------------------------------------

void levelsEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const double inB = e.value("inBlack", 0), inW = std::max(inB + 1, e.value("inWhite", 255));
    const double gamma = std::max(0.01, e.value("gamma", 1.0));
    const double outB = e.value("outBlack", 0), outW = e.value("outWhite", 255);
    const int channel = static_cast<int>(e.value("channel", 0));
    std::array<std::uint8_t, 256> lut{};
    for (int v = 0; v < 256; ++v) {
        const double t = std::clamp((v - inB) / (inW - inB), 0.0, 1.0);
        lut[static_cast<std::size_t>(v)] = to8(outB + (outW - outB) * std::pow(t, 1.0 / gamma));
    }
    const bool on[3] = {channel == 0 || channel == 1, channel == 0 || channel == 2, channel == 0 || channel == 3};
    const bool mixed = e.value("mix", 0) > 0;
    const RgbaImage original = mixed ? img.image : RgbaImage();
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        for (int c = 0; c < 3; ++c) {
            if (on[c]) {
                p[c] = lut[p[c]];
            }
        }
    });
    if (mixed) {
        applyMix(img, original, e);
    }
}

bool levelsIdentity(const model::Effect& e)
{
    return (e.value("inBlack", 0) == 0 && e.value("inWhite", 255) == 255 && e.value("gamma", 1.0) == 1.0 &&
            e.value("outBlack", 0) == 0 && e.value("outWhite", 255) == 255) ||
           fullyMixed(e);
}

// ---- LUT --------------------------------------------------------------------------------

/// A parsed .cube file: 3D (size^3 entries, red fastest) or 1D (size entries).
struct Lut {
    int size = 0;
    bool is3d = true;
    std::array<double, 3> domainMin{0, 0, 0};
    std::array<double, 3> domainMax{1, 1, 1};
    std::vector<std::array<float, 3>> table;
};

std::shared_ptr<const Lut> parseCube(const std::string& text)
{
    auto lut = std::make_shared<Lut>();
    std::istringstream in(text);
    std::string line;
    int size3 = 0, size1 = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        std::istringstream ls(line.substr(first));
        if (std::isalpha(static_cast<unsigned char>(line[first]))) {
            std::string word;
            ls >> word;
            if (word == "LUT_3D_SIZE") {
                ls >> size3;
            } else if (word == "LUT_1D_SIZE") {
                ls >> size1;
            } else if (word == "DOMAIN_MIN") {
                ls >> lut->domainMin[0] >> lut->domainMin[1] >> lut->domainMin[2];
            } else if (word == "DOMAIN_MAX") {
                ls >> lut->domainMax[0] >> lut->domainMax[1] >> lut->domainMax[2];
            } // TITLE and others: ignored
            continue;
        }
        std::array<float, 3> v{};
        if (ls >> v[0] >> v[1] >> v[2]) {
            lut->table.push_back(v);
        }
    }
    if (size3 >= 2 && size3 <= 256 && lut->table.size() == static_cast<std::size_t>(size3) * static_cast<std::size_t>(size3) * static_cast<std::size_t>(size3)) {
        lut->size = size3;
        lut->is3d = true;
        return lut;
    }
    if (size1 >= 2 && size1 <= 65536 && lut->table.size() == static_cast<std::size_t>(size1)) {
        lut->size = size1;
        lut->is3d = false;
        return lut;
    }
    return nullptr;
}

/// Parsed LUTs by file, re-read when the file changes.
std::shared_ptr<const Lut> loadLut(const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::string, std::pair<std::filesystem::file_time_type, std::shared_ptr<const Lut>>> cache;
    std::error_code ec;
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    const auto stamp = std::filesystem::last_write_time(p, ec);
    if (ec) {
        return nullptr;
    }
    const std::lock_guard lock(mutex);
    if (const auto it = cache.find(path); it != cache.end() && it->second.first == stamp) {
        return it->second.second;
    }
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    auto lut = parseCube(ss.str());
    cache[path] = {stamp, lut};
    return lut;
}

std::array<double, 3> applyLut(const Lut& lut, double r, double g, double b)
{
    double in[3] = {r, g, b};
    for (int c = 0; c < 3; ++c) {
        const double span = lut.domainMax[static_cast<std::size_t>(c)] - lut.domainMin[static_cast<std::size_t>(c)];
        in[c] = std::clamp((in[c] - lut.domainMin[static_cast<std::size_t>(c)]) / (span > 0 ? span : 1.0), 0.0, 1.0) *
                (lut.size - 1);
    }
    if (!lut.is3d) {
        std::array<double, 3> out{};
        for (int c = 0; c < 3; ++c) {
            const auto i0 = static_cast<std::size_t>(std::floor(in[c]));
            const auto i1 = std::min<std::size_t>(i0 + 1, static_cast<std::size_t>(lut.size - 1));
            const double t = in[c] - static_cast<double>(i0);
            out[static_cast<std::size_t>(c)] =
                lut.table[i0][static_cast<std::size_t>(c)] * (1 - t) + lut.table[i1][static_cast<std::size_t>(c)] * t;
        }
        return out;
    }
    // Trilinear.
    const int n = lut.size;
    int i0[3], i1[3];
    double f[3];
    for (int c = 0; c < 3; ++c) {
        i0[c] = static_cast<int>(std::floor(in[c]));
        i1[c] = std::min(i0[c] + 1, n - 1);
        f[c] = in[c] - i0[c];
    }
    auto at = [&](int ri, int gi, int bi) -> const std::array<float, 3>& {
        return lut.table[static_cast<std::size_t>(ri + n * (gi + n * bi))];
    };
    std::array<double, 3> out{};
    for (int c = 0; c < 3; ++c) {
        const auto k = static_cast<std::size_t>(c);
        const double c00 = at(i0[0], i0[1], i0[2])[k] * (1 - f[0]) + at(i1[0], i0[1], i0[2])[k] * f[0];
        const double c10 = at(i0[0], i1[1], i0[2])[k] * (1 - f[0]) + at(i1[0], i1[1], i0[2])[k] * f[0];
        const double c01 = at(i0[0], i0[1], i1[2])[k] * (1 - f[0]) + at(i1[0], i0[1], i1[2])[k] * f[0];
        const double c11 = at(i0[0], i1[1], i1[2])[k] * (1 - f[0]) + at(i1[0], i1[1], i1[2])[k] * f[0];
        const double c0 = c00 * (1 - f[1]) + c10 * f[1];
        const double c1 = c01 * (1 - f[1]) + c11 * f[1];
        out[k] = c0 * (1 - f[2]) + c1 * f[2];
    }
    return out;
}

void lutEffect(EffectedImage& img, const model::Effect& e, const EffectContext&)
{
    const auto lut = loadLut(e.textValue("file"));
    if (!lut) {
        return; // no file / unreadable: unchanged
    }
    const double s = e.value("strength", 100) / 100.0;
    // 8-bit input: a table per possible (r, g, b) would be 16M entries; do it per pixel.
    forEachVisiblePixel(img.image, [&](std::uint8_t* p) {
        const auto o = applyLut(*lut, p[0] / 255.0, p[1] / 255.0, p[2] / 255.0);
        for (int c = 0; c < 3; ++c) {
            p[c] = to8(p[c] + (o[static_cast<std::size_t>(c)] * 255.0 - p[c]) * s);
        }
    });
}

bool lutIdentity(const model::Effect& e)
{
    return e.textValue("file").empty() || e.value("strength", 100) <= 0.0;
}

model::EffectParamInfo curveParam(const char* key, const char* label, const char* description)
{
    model::EffectParamInfo p;
    p.key = key;
    p.label = label;
    p.type = model::EffectParamType::Text;
    p.ui = model::ParamUi::Curve;
    p.defaultText = model::kIdentityCurve;
    p.description = description;
    p.animatable = false;
    return p;
}

} // namespace

/// For tests: parses .cube text and maps one colour (0..1). Empty when invalid.
std::optional<std::array<double, 3>> cubeLookupForTest(const std::string& cubeText, double r, double g, double b)
{
    const auto lut = parseCube(cubeText);
    if (!lut) {
        return std::nullopt;
    }
    return applyLut(*lut, r, g, b);
}

EffectDefinition defineToneCurve()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kToneCurve;
    d.info.name = "トーンカーブ";
    d.info.description = "曲線で明るさとコントラストを細かく調整します。RGB の曲線のあとに各色の曲線が掛かります";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        curveParam("master", "RGB", "クリックで点を追加、ドラッグで移動、右クリックで削除"),
        curveParam("red", "赤 (R)", "赤だけの曲線"),
        curveParam("green", "緑 (G)", "緑だけの曲線"),
        curveParam("blue", "青 (B)", "青だけの曲線"),
        mixParam(),
    };
    d.video = makeProcessor(&toneCurveEffect, &toneCurveIdentity);
    return d;
}

EffectDefinition defineLevels()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kLevels;
    d.info.name = "レベル補正";
    d.info.description = "入力の黒・白とガンマ、出力の黒・白で明るさの範囲を整えます";
    d.info.category = model::EffectCategory::Color;
    d.info.params = {
        choiceParam("channel", "チャンネル", {"RGB", "赤 (R)", "緑 (G)", "青 (B)"}, 0),
        numberParam("inBlack", "入力の黒", 0, 254, 0, 1, 0, "", "この値以下を黒にします"),
        numberParam("inWhite", "入力の白", 1, 255, 255, 1, 0, "", "この値以上を白にします"),
        numberParam("gamma", "ガンマ", 0.1, 10, 1.0, 0.01, 2, "", "1 より大きいと中間が明るく、小さいと暗くなります"),
        numberParam("outBlack", "出力の黒", 0, 255, 0, 1, 0, ""),
        numberParam("outWhite", "出力の白", 0, 255, 255, 1, 0, ""),
        mixParam(),
    };
    d.video = makeProcessor(&levelsEffect, &levelsIdentity);
    return d;
}

EffectDefinition defineLut()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kLut;
    d.info.name = "LUT";
    d.info.description = "カラーグレーディング用の LUT ファイル（.cube、3D / 1D）を適用します";
    d.info.category = model::EffectCategory::Color;
    model::EffectParamInfo file;
    file.key = "file";
    file.label = "LUT ファイル";
    file.type = model::EffectParamType::Text;
    file.ui = model::ParamUi::File;
    file.fileFilter = "LUT (*.cube)";
    file.animatable = false;
    file.description = "読めないファイルのときは何もしません";
    d.info.params = {
        file,
        numberParam("strength", "強度", 0, 100, 100, 1, 0, "%"),
    };
    d.video = makeProcessor(&lutEffect, &lutIdentity);
    return d;
}

} // namespace destiny::render::builtin
