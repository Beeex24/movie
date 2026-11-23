#pragma once

#include "destiny/core/Uuid.h"
#include "destiny/model/Keyframe.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace destiny::model {

enum class ClipKind;

using EffectId = Uuid;

/// What an effect processes.
enum class EffectTarget {
    Visual, ///< video, image and text objects (pixels)
    Audio,  ///< audio objects (samples)
};

enum class EffectParamType {
    Number, ///< any value in [min, max]
    Bool,   ///< 0 or 1 (shown as a check box)
};

/// Description of one parameter. All values are stored as double so the same
/// value type can become animatable in Phase 8 (keyframes).
///
/// Pixel parameters are in "object pixels": project pixels of the object at
/// its standard scale 1. Renderers multiply them by the object's current
/// scale, so an effect looks the same when the object is resized or the
/// preview runs at a lower resolution.
struct EffectParamInfo {
    std::string key;   ///< stable identifier stored in project files
    std::string label; ///< user-facing (Japanese)
    EffectParamType type = EffectParamType::Number;
    double min = 0.0;
    double max = 1.0;
    double defaultValue = 0.0;
    double step = 1.0;
    int decimals = 0;
    std::string unit; ///< shown after the value ("px", "%", "°", "秒")
};

/// Static description of an effect kind (the "descriptor" half of an effect;
/// the processing half lives in the render module). This is the prototype of
/// the plugin API: an external plugin will provide one of these plus a
/// processing function.
struct EffectInfo {
    std::string type;  ///< stable id, e.g. "destiny.blur" (plugins: "vendor.name")
    int version = 1;   ///< bumped when the meaning of the parameters changes
    std::string name;  ///< user-facing (Japanese)
    std::string category;
    EffectTarget target = EffectTarget::Visual;
    std::vector<EffectParamInfo> params;

    [[nodiscard]] const EffectParamInfo* param(std::string_view key) const;
    [[nodiscard]] bool appliesTo(ClipKind kind) const;
};

/// One effect instance in a clip's ordered effect stack (processed first to last).
struct Effect {
    EffectId id;      ///< unique within its clip
    std::string type; ///< EffectInfo::type
    int version = 1;
    bool enabled = true;
    std::map<std::string, double> params;
    /// Keyframed parameters (by parameter key); they replace `params` values.
    std::map<std::string, Animation> animations;

    /// The stored value, or `fallback` when the parameter is missing.
    [[nodiscard]] double value(const std::string& key, double fallback = 0.0) const;
    friend bool operator==(const Effect&, const Effect&) = default;
};

/// Built-in effect type ids.
namespace effect_type {
inline constexpr const char* kColor = "destiny.color";
inline constexpr const char* kBlur = "destiny.blur";
inline constexpr const char* kSharpen = "destiny.sharpen";
inline constexpr const char* kCrop = "destiny.crop";
inline constexpr const char* kScale = "destiny.scale";
inline constexpr const char* kRotate = "destiny.rotate";
inline constexpr const char* kFade = "destiny.fade";
inline constexpr const char* kVolume = "destiny.volume";
} // namespace effect_type

/// All effects known to this build, in menu order.
[[nodiscard]] const std::vector<EffectInfo>& effectCatalog();
/// nullptr for unknown types (e.g. from a newer version or a missing plugin).
[[nodiscard]] const EffectInfo* findEffectInfo(std::string_view type);

/// A new effect with a fresh id and every parameter at its default.
[[nodiscard]] Effect makeEffect(const EffectInfo& info);

/// Fills missing parameters with defaults and clamps known parameters into
/// range (used when loading files). Unknown types and unknown keys are kept
/// unchanged so nothing is lost when a file is opened by an older version.
void normalizeEffect(Effect& effect);

} // namespace destiny::model
