#pragma once

#include "destiny/model/Effect.h"

#include <filesystem>
#include <string>
#include <vector>

namespace destiny::model {

/// Saved settings of one effect, reusable on any clip ("プリセット").
/// Stored locally as JSON: <folder>/<effect type>/<name>.json.
///
/// Planned extension (not implemented): chain presets holding several
/// effects in order, with a thumbnail; the JSON has a "kind" field for that.
struct EffectPreset {
    std::string name;
    std::string description;
    std::string effectType;
    int effectVersion = 1;
    std::map<std::string, double> params;
    std::map<std::string, std::string> text;

    friend bool operator==(const EffectPreset&, const EffectPreset&) = default;
};

/// Preset holding the current values of an effect (keyframes are not part of presets).
[[nodiscard]] EffectPreset presetFromEffect(const Effect& effect, std::string name, std::string description = {});

[[nodiscard]] std::string presetToJson(const EffectPreset& preset);
/// Empty name / type or malformed JSON -> nullopt (and *error).
[[nodiscard]] std::optional<EffectPreset> presetFromJson(const std::string& json, std::string* error = nullptr);

/// File-system store. Names may contain any characters; they are made safe
/// for file names (Windows' reserved characters become '_').
[[nodiscard]] std::string savePreset(const std::filesystem::path& folder, const EffectPreset& preset);
/// Presets of one effect type, sorted by name.
[[nodiscard]] std::vector<EffectPreset> loadPresets(const std::filesystem::path& folder, const std::string& effectType);
[[nodiscard]] std::string deletePreset(const std::filesystem::path& folder, const std::string& effectType,
                                       const std::string& name);
[[nodiscard]] std::string presetFileName(const std::string& name);

} // namespace destiny::model
