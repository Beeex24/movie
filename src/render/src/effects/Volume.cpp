#include "BuiltinEffects.h"

namespace destiny::render::builtin {

EffectDefinition defineVolume()
{
    EffectDefinition d;
    d.info.type = model::effect_type::kVolume;
    d.info.name = "音量調整";
    d.info.description = "音量を変えます（クリップの音量・トラックの音量と掛け合わされます）";
    d.info.category = model::EffectCategory::Audio;
    d.info.target = model::EffectTarget::Audio;
    d.info.params = {numberParam("gain", "音量", 0, 400, 100, 1, 0, "%", "100% で元の音量")};
    d.audioGain = AudioGainDefinition{"gain", 0.01, 0.0, 400.0};
    return d;
}

} // namespace destiny::render::builtin
