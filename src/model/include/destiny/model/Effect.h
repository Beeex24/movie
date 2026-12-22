#pragma once

#include "destiny/core/Uuid.h"
#include "destiny/model/Keyframe.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace destiny::model {

enum class ClipKind;

using EffectId = Uuid;

/// What an effect processes.
enum class EffectTarget {
    Visual,     ///< video, image and text objects (pixels)
    Audio,      ///< audio objects (samples)
    Transition, ///< シーンチェンジ: switches from one picture to another (Clip::transitionIn), not in effect chains
    Generator,  ///< カスタムオブジェクト: draws a custom object (Clip::generator), not in effect chains
};

/// Menu groups of the effect browser (in this order).
enum class EffectCategory {
    Blur,      ///< ブラー・ぼかし
    Color,     ///< 色調・色彩
    Transform, ///< 画面変形
    Light,     ///< 光・発光
    Staging,   ///< 演出
    Texture,   ///< ノイズ・質感
    Special,   ///< 特殊エフェクト
    Audio,     ///< 音声
    Other,     ///< その他
};
[[nodiscard]] const char* categoryName(EffectCategory c) noexcept;
[[nodiscard]] const std::vector<EffectCategory>& allCategories();

/// Kinds of parameter values. How each is stored in Effect:
///   Number, Integer, Bool (0/1), Choice (index), Color (0xRRGGBBAA)
///       -> params[key] (double; every value up to 2^53 is exact)
///   Point -> params[key + ".x"] and params[key + ".y"]
///   Text  -> text[key]
/// Numbers, integers and point components can have keyframes.
enum class EffectParamType { Number, Integer, Bool, Choice, Color, Point, Text };

/// Preferred control for numbers (the UI decides the rest from the type).
enum class ParamUi {
    Slider,  ///< slider + numeric box (default for Number / Integer)
    SpinBox, ///< numeric box only (wide ranges such as positions)
    /// Text parameters only:
    Curve,   ///< a tone curve: "x,y x,y ..." with 0..255 points (curve editor)
    File,    ///< a file path (line edit + 参照…), EffectParamInfo::fileFilter
};

/// Points of a Curve text parameter: "x,y x,y ..." (0..255), sorted by x,
/// duplicates and invalid pairs dropped. Fewer than two points: the identity line.
[[nodiscard]] std::vector<std::pair<double, double>> parseCurvePoints(std::string_view text);
[[nodiscard]] std::string formatCurvePoints(const std::vector<std::pair<double, double>>& points);
/// 256-entry table through the points (monotone cubic, Fritsch-Carlson), clamped to 0..255.
[[nodiscard]] std::vector<double> curveTable(const std::vector<std::pair<double, double>>& points);
inline constexpr const char* kIdentityCurve = "0,0 255,255";

/// Everything the UI and the engine need to know about one parameter. The
/// settings UI is generated from these, so adding an effect never needs
/// hand-written widgets.
///
/// Pixel parameters are in "object pixels": project pixels of the object at
/// its standard scale 1. Renderers multiply them by the object's current
/// scale, so an effect looks the same when the object is resized or the
/// preview runs at a lower resolution.
struct EffectParamInfo {
    std::string key;   ///< stable identifier stored in project files
    std::string label; ///< user-facing (Japanese)
    EffectParamType type = EffectParamType::Number;
    double min = 0.0;  ///< Number / Integer / Point components
    double max = 1.0;
    double defaultValue = 0.0; ///< Point: x. Color: 0xRRGGBBAA. Choice: index
    double step = 1.0;
    int decimals = 0;
    std::string unit;        ///< shown after the value ("px", "%", "°", "秒")
    std::string description; ///< tool tip
    ParamUi ui = ParamUi::Slider;
    bool animatable = true;           ///< may get keyframes (numeric kinds only)
    std::vector<std::string> choices; ///< Choice: labels (value = index)
    double defaultY = 0.0;            ///< Point: default y
    std::string defaultText;          ///< Text
    std::string fileFilter;           ///< Text with ui File: dialog filter, e.g. "LUT (*.cube)"
    /// Point: shown as a draggable handle on the preview (e.g. a blur centre).
    /// The value is in object pixels (multiplied by the object's scale like
    /// other pixel values), relative to `handleOrigin`.
    bool previewHandle = false;
    enum class HandleOrigin {
        ImageCenter,  ///< centre of the object's (effected) image, e.g. a blur centre
        ObjectAnchor, ///< the object's position (reference point), e.g. a rotation pivot
        /// A point of the image this effect receives (after the effects
        /// before it): its centre plus handleFraction x its size. The value is
        /// an offset from there, e.g. a corner of コーナーピン (-0.5, -0.5).
        EffectInput,
    };
    HandleOrigin handleOrigin = HandleOrigin::ImageCenter;
    double handleFractionX = 0.0; ///< EffectInput: -0.5 (left) .. 0.5 (right)
    double handleFractionY = 0.0; ///< EffectInput: -0.5 (top) .. 0.5 (bottom)
    /// The handle is shown only while every condition holds (e.g. a path
    /// vertex: the shape is パス and there are at least that many vertices).
    struct HandleCondition {
        std::string key; ///< numeric key of another parameter of the same effect
        double min = -1e300;
        double max = 1e300;
        friend bool operator==(const HandleCondition&, const HandleCondition&) = default;
    };
    std::vector<HandleCondition> handleWhen;

    /// Keys under which the value is stored in Effect::params (Point: two).
    [[nodiscard]] std::vector<std::string> numericKeys() const;
    [[nodiscard]] bool isNumericValue() const noexcept { return type != EffectParamType::Text; }
    /// Can this parameter get keyframes?
    [[nodiscard]] bool keyframeable() const noexcept;
};

/// Static description of an effect kind: the "descriptor" half of an effect.
/// The processing half lives in the render module; both are registered
/// together by the effect's own source file (see render/EffectDefinition.h).
/// This is also the prototype of the plugin API.
struct EffectInfo {
    std::string type;  ///< stable id, e.g. "destiny.blur" (plugins: "vendor.name")
    int version = 1;   ///< bumped when the meaning of the parameters changes
    std::string name;  ///< user-facing (Japanese)
    std::string description;
    EffectCategory category = EffectCategory::Other;
    EffectTarget target = EffectTarget::Visual;
    std::vector<EffectParamInfo> params;
    /// Generators: they get the object's recent positions (ライン(移動軌跡)) /
    /// draw through the camera themselves (ランダム小物配置(カメラ制御)).
    bool generatorTrail = false;
    bool generatorCamera = false;

    [[nodiscard]] const EffectParamInfo* param(std::string_view key) const;
    /// The parameter a stored numeric key belongs to ("center.x" -> center).
    [[nodiscard]] const EffectParamInfo* paramForNumericKey(std::string_view key) const;
    [[nodiscard]] bool appliesTo(ClipKind kind) const;
};

/// One effect instance in a clip's ordered effect chain (processed first to last).
/// The same effect type may appear several times in a chain.
struct Effect {
    EffectId id;      ///< unique within its clip
    std::string type; ///< EffectInfo::type
    int version = 1;
    bool enabled = true;
    std::string name; ///< user's label; empty = the effect's name
    std::map<std::string, double> params;
    std::map<std::string, std::string> text; ///< Text parameters
    /// Keyframed numeric values (by numeric key); they replace `params` values.
    std::map<std::string, Animation> animations;

    /// The stored value, or `fallback` when the parameter is missing.
    [[nodiscard]] double value(const std::string& key, double fallback = 0.0) const;
    [[nodiscard]] std::string textValue(const std::string& key, const std::string& fallback = {}) const;
    friend bool operator==(const Effect&, const Effect&) = default;
};

/// Built-in effect type ids (their definitions live in render/effects/).
namespace effect_type {
inline constexpr const char* kColor = "destiny.color";
inline constexpr const char* kBlur = "destiny.blur";
inline constexpr const char* kSharpen = "destiny.sharpen";
inline constexpr const char* kPartialBlur = "destiny.partialblur";
inline constexpr const char* kCrop = "destiny.crop";
inline constexpr const char* kScale = "destiny.scale";
inline constexpr const char* kRotate = "destiny.rotate";
inline constexpr const char* kFlip = "destiny.flip"; ///< 反転 (0.30.0)
// Additional phase 1 (0.31.0)
inline constexpr const char* kChromaKey = "destiny.chromakey";
inline constexpr const char* kLumaKey = "destiny.lumakey";
inline constexpr const char* kMask = "destiny.mask";
inline constexpr const char* kDisplacement = "destiny.displacement";
inline constexpr const char* kToneCurve = "destiny.tonecurve";
inline constexpr const char* kLevels = "destiny.levels";
inline constexpr const char* kLut = "destiny.lut";
inline constexpr const char* kCornerPin = "destiny.cornerpin";
inline constexpr const char* kMeshWarp = "destiny.meshwarp";
inline constexpr const char* kBezierWarp = "destiny.bezierwarp";
inline constexpr const char* kTurbulentDisplace = "destiny.turbulentdisplace";
inline constexpr const char* kLensFlare = "destiny.lensflare";
inline constexpr const char* kBloom = "destiny.bloom";
inline constexpr const char* kChromaticAberration = "destiny.chromaticaberration";
inline constexpr const char* kFractalNoise = "destiny.fractalnoise";
inline constexpr const char* kShape = "destiny.shape"; ///< シェイプ (a generator, docs/SHAPES.md)
inline constexpr const char* kFade = "destiny.fade";
inline constexpr const char* kVolume = "destiny.volume";
// Effect phase 2 (colour)
inline constexpr const char* kColorTone = "destiny.colortone";
inline constexpr const char* kMonochrome = "destiny.monochrome";
inline constexpr const char* kInvert = "destiny.invert";
inline constexpr const char* kColorShift = "destiny.colorshift";
inline constexpr const char* kColorRange = "destiny.colorrange";
// Effect phase 3 (blur)
inline constexpr const char* kRadialBlur = "destiny.radialblur";
inline constexpr const char* kMotionBlur = "destiny.motionblur";
inline constexpr const char* kLensBlur = "destiny.lensblur";
inline constexpr const char* kDirectionalBlur = "destiny.directionalblur";
inline constexpr const char* kEdge = "destiny.edge";
// Effect phase 4 (transform)
inline constexpr const char* kRaster = "destiny.raster";
inline constexpr const char* kMosaic = "destiny.mosaic";
inline constexpr const char* kVibrate = "destiny.vibrate";
// Effect phase 5 (light / staging)
inline constexpr const char* kGlow = "destiny.glow";
inline constexpr const char* kEmission = "destiny.emission";
inline constexpr const char* kDiffuse = "destiny.diffuse";
inline constexpr const char* kFlash = "destiny.flash";
inline constexpr const char* kWipe = "destiny.wipe";
// Effect phase 6 (staging)
inline constexpr const char* kImageLoop = "destiny.imageloop";
inline constexpr const char* kRgbShift = "destiny.rgbshift";
inline constexpr const char* kChannelSplit = "destiny.channelsplit";
// Transitions (シーンチェンジ), target Transition
inline constexpr const char* kTransitionFade = "destiny.transition.fade";
inline constexpr const char* kTransitionCrossfade = "destiny.transition.crossfade";
inline constexpr const char* kTransitionWipe = "destiny.transition.wipe";
inline constexpr const char* kTransitionMask = "destiny.transition.mask";
} // namespace effect_type

/// All registered effects, in registration (= menu) order. Shortcut for
/// effectRegistry().all(); see EffectRegistry.h.
[[nodiscard]] std::vector<const EffectInfo*> effectCatalog();
/// nullptr for unknown types (e.g. from a newer version or a missing plugin).
[[nodiscard]] const EffectInfo* findEffectInfo(std::string_view type);

/// A new effect with a fresh id and every parameter at its default.
[[nodiscard]] Effect makeEffect(const EffectInfo& info);

/// Checks one value for a parameter (numeric key: Point components use
/// "key.x"/"key.y"). Returns an error message or empty.
[[nodiscard]] std::string checkParamValue(const EffectParamInfo& p, double value);

/// Fills missing parameters with defaults and clamps known parameters into
/// range (used when loading files). Unknown types and unknown keys are kept
/// unchanged so nothing is lost when a file is opened by an older version.
void normalizeEffect(Effect& effect);

/// "#RRGGBBAA" <-> 0xRRGGBBAA (colors in project files are readable text).
[[nodiscard]] std::string colorToString(std::uint32_t rgba);
[[nodiscard]] std::optional<std::uint32_t> colorFromString(std::string_view text);

} // namespace destiny::model
