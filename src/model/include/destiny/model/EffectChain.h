#pragma once

#include "destiny/model/TimelineEdit.h"

#include <string>
#include <vector>

namespace destiny::model {

struct EffectPreset;

/// Operations on one clip's effect chain (the ordered list of effect
/// instances, processed first to last). Pure functions: they change the
/// vector or explain why not, and leave it untouched on failure. The
/// edit::*Effect functions find the clip and call these; any other owner of
/// a chain (later: tracks, scenes) can reuse them unchanged.
namespace chain {

/// Inserts at `index` (clamped). The type must be registered and suit `kind`
/// (visual vs audio); missing parameters get defaults, invalid values are refused.
EditResult add(std::vector<Effect>& c, ClipKind kind, Effect effect, std::size_t index);
EditResult remove(std::vector<Effect>& c, const EffectId& id);
/// Copy (parameters, keyframes, name, enabled) right after the original.
EditResult duplicate(std::vector<Effect>& c, const EffectId& id, const EffectId& newId);
EditResult move(std::vector<Effect>& c, const EffectId& id, std::size_t newIndex);
EditResult setEnabled(std::vector<Effect>& c, const EffectId& id, bool enabled);
/// Numeric key (Point components: "key.x"/"key.y"). Refused for unknown types.
EditResult setParam(std::vector<Effect>& c, const EffectId& id, const std::string& key, double value);
EditResult setText(std::vector<Effect>& c, const EffectId& id, const std::string& key, std::string value);
/// Defaults for every parameter, keyframes removed; enabled state and name kept.
EditResult reset(std::vector<Effect>& c, const EffectId& id);
EditResult rename(std::vector<Effect>& c, const EffectId& id, std::string name);
/// Sets the preset's values (same effect type; values clamped into range,
/// unknown keys ignored) and removes keyframes of the values it sets.
EditResult applyPreset(std::vector<Effect>& c, const EffectId& id, const EffectPreset& preset);

/// Index of an effect, or -1.
[[nodiscard]] int indexOf(const std::vector<Effect>& c, const EffectId& id);

} // namespace chain

} // namespace destiny::model
