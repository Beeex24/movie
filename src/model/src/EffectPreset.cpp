#include "destiny/model/EffectPreset.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

namespace destiny::model {

using nlohmann::json;
namespace fs = std::filesystem;

namespace {

fs::path u8path(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

} // namespace

EffectPreset presetFromEffect(const Effect& effect, std::string name, std::string description)
{
    EffectPreset p;
    p.name = std::move(name);
    p.description = std::move(description);
    p.effectType = effect.type;
    p.effectVersion = effect.version;
    p.params = effect.params;
    p.text = effect.text;
    return p;
}

std::string presetToJson(const EffectPreset& p)
{
    json j;
    j["format"] = "destiny-effect-preset";
    j["formatVersion"] = 1;
    j["kind"] = "effect"; // later: "chain"
    j["name"] = p.name;
    j["description"] = p.description;
    j["effectType"] = p.effectType;
    j["effectVersion"] = p.effectVersion;
    j["params"] = p.params;
    j["text"] = p.text;
    return j.dump(2);
}

std::optional<EffectPreset> presetFromJson(const std::string& text, std::string* error)
{
    auto fail = [&](const std::string& why) -> std::optional<EffectPreset> {
        if (error) {
            *error = why;
        }
        return std::nullopt;
    };
    try {
        const json j = json::parse(text);
        if (j.value("format", "") != "destiny-effect-preset") {
            return fail("プリセットのファイルではありません");
        }
        if (j.value("kind", "effect") != "effect") {
            return fail("このバージョンでは読めない種類のプリセットです");
        }
        EffectPreset p;
        p.name = j.value("name", "");
        p.description = j.value("description", "");
        p.effectType = j.value("effectType", "");
        p.effectVersion = j.value("effectVersion", 1);
        if (p.name.empty() || p.effectType.empty()) {
            return fail("プリセットの名前かエフェクトの種類がありません");
        }
        if (j.contains("params")) {
            for (const auto& [k, v] : j.at("params").items()) {
                if (v.is_number()) {
                    p.params[k] = v.get<double>();
                }
            }
        }
        if (j.contains("text")) {
            for (const auto& [k, v] : j.at("text").items()) {
                if (v.is_string()) {
                    p.text[k] = v.get<std::string>();
                }
            }
        }
        return p;
    } catch (const std::exception& e) {
        return fail(std::string("プリセットを読めません：") + e.what());
    }
}

std::string presetFileName(const std::string& name)
{
    std::string out;
    for (char c : name) {
        const bool reserved = c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                              c == '>' || c == '|' || static_cast<unsigned char>(c) < 0x20;
        out += reserved ? '_' : c;
    }
    // Windows does not allow names ending with a dot or space.
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
        out.back() = '_';
    }
    if (out.empty()) {
        out = "_";
    }
    return out + ".json";
}

std::string savePreset(const fs::path& folder, const EffectPreset& preset)
{
    if (preset.name.empty()) {
        return "プリセットの名前を入力してください";
    }
    const fs::path dir = folder / u8path(presetFileName(preset.effectType)).stem();
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        return "プリセットのフォルダを作れません：" + ec.message();
    }
    std::ofstream out(dir / u8path(presetFileName(preset.name)), std::ios::binary | std::ios::trunc);
    out << presetToJson(preset);
    out.close();
    if (!out) {
        return "プリセットを保存できません";
    }
    return {};
}

std::vector<EffectPreset> loadPresets(const fs::path& folder, const std::string& effectType)
{
    std::vector<EffectPreset> out;
    const fs::path dir = folder / u8path(presetFileName(effectType)).stem();
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return out;
    }
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".json") {
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        std::stringstream buf;
        buf << in.rdbuf();
        if (auto p = presetFromJson(buf.str()); p && p->effectType == effectType) {
            out.push_back(std::move(*p));
        }
    }
    std::sort(out.begin(), out.end(), [](const EffectPreset& a, const EffectPreset& b) { return a.name < b.name; });
    return out;
}

std::string deletePreset(const fs::path& folder, const std::string& effectType, const std::string& name)
{
    std::error_code ec;
    const fs::path file = folder / u8path(presetFileName(effectType)).stem() / u8path(presetFileName(name));
    if (!fs::remove(file, ec) || ec) {
        return "プリセットを削除できません";
    }
    return {};
}

} // namespace destiny::model
