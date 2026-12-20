#pragma once

#include "destiny/core/FrameRate.h"
#include "destiny/core/Time.h"
#include "destiny/core/Uuid.h"
#include "destiny/model/Effect.h"
#include "destiny/model/MediaLibrary.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace destiny::model {

using ClipId = Uuid;
using TrackId = Uuid;
using SceneId = Uuid;
using LinkId = Uuid;

/// Tracks are AviUtl-style layers. A Video track holds any visual object
/// (video, image, text); an Audio track holds audio objects.
enum class TrackKind { Video, Audio };

/// Camera: a camera control object (カメラ制御). Not media and not drawn:
/// it films the extended (3D) objects on the layers below it
/// (docs/CAMERA.md). New kinds go at the end (values are used as indices).
/// Custom: a カスタムオブジェクト (focus lines, snow, a counter, a Lua script
/// ...) drawn by a generator (Clip::generator); see docs/CUSTOM_OBJECTS.md.
enum class ClipKind { Video, Audio, Image, Text, Camera, Custom, Null };

/// Objects with a placement (video, image, text, custom objects, and the
/// Null object, which has a placement but is never drawn).
[[nodiscard]] bool isVisual(ClipKind kind) noexcept;

/// How a visual object is drawn. Standard: the 2D placement used since the
/// first version (unchanged). Extended (拡張描画): a textured plane in 3D
/// space, seen in perspective.
enum class RenderMode { Standard, Extended };

/// How a visual object is combined with what is below it (合成モード, as in
/// AviUtl). B(base, object) per channel on 0..1 colours; docs/BLEND.md.
enum class BlendMode {
    Normal,      ///< 通常: the object over the base
    Add,         ///< 加算: min(1, b + s)
    Subtract,    ///< 減算: max(0, b - s)
    Multiply,    ///< 乗算: b * s
    Screen,      ///< スクリーン: 1 - (1 - b)(1 - s)
    Overlay,     ///< オーバーレイ: multiply or screen by the base
    Lighten,     ///< 比較(明): max(b, s)
    Darken,      ///< 比較(暗): min(b, s)
    Luminosity,  ///< 輝度: the object's luminance with the base's hue and saturation
    Color,       ///< 色差: the object's hue and saturation with the base's luminance
    LinearBurn,  ///< 陰影: max(0, b + s - 1)
    LinearLight, ///< 明暗: clamp(b + 2s - 1)
    Difference,  ///< 差分: |b - s|
};
inline constexpr int kBlendModeCount = 13;

/// トラックマット / アルファマット: a visual object shows only where the
/// object on the video track just above it (in the timeline) is opaque
/// (Alpha) or bright (Luma), or the opposite (inverted). That object, the
/// matte, is then not drawn itself unless Clip::matteKeepSource.
enum class TrackMatte { None, Alpha, AlphaInverted, Luma, LumaInverted };
[[nodiscard]] const char* toString(TrackMatte m) noexcept;
[[nodiscard]] std::optional<TrackMatte> trackMatteFromString(std::string_view s) noexcept;
[[nodiscard]] const char* toString(BlendMode mode) noexcept;
[[nodiscard]] std::optional<BlendMode> blendModeFromString(std::string_view s) noexcept;

[[nodiscard]] TrackKind trackKindFor(ClipKind kind) noexcept;
/// Media whose length is limited by the source file (video/audio).
[[nodiscard]] bool hasSourceLength(ClipKind kind) noexcept;

/// Placement of a visual object. AviUtl-style coordinates:
/// (x, y) is the object's centre relative to the canvas centre, in project
/// pixels (y grows downwards). Scale 1.0 = the object fitted into the canvas
/// keeping its aspect ratio (text: its natural size). Rotation in degrees,
/// clockwise. These become animatable values in Phase 8 (keyframes).
/// Placement of a visual object, in project pixels and degrees.
/// Standard drawing (RenderMode::Standard) uses x, y, scaleX, scaleY,
/// rotation and opacity only. Extended drawing (3D, see docs/CAMERA.md) uses
/// all of them: X right, Y down, Z away from the viewer; `rotation` is the
/// rotation around Z; rotations are applied X, then Y, then Z. The anchor is
/// the point of the object (object units, before scaling, relative to its
/// centre) that sits at (x, y, z) and that rotation and scaling are around.
/// New members go at the end: aggregate initialisation keeps its meaning.
struct Transform {
    double x = 0.0;
    double y = 0.0;
    double scaleX = 1.0;
    double scaleY = 1.0;
    double rotation = 0.0; ///< clockwise on screen; around Z in extended drawing
    double opacity = 1.0; ///< 0..1
    double z = 0.0;
    double rotationX = 0.0;
    double rotationY = 0.0;
    double scaleZ = 1.0;
    double anchorX = 0.0;
    double anchorY = 0.0;
    double anchorZ = 0.0;

    friend bool operator==(const Transform&, const Transform&) = default;
};

/// Settings of a camera control object (ClipKind::Camera), in project
/// pixels and degrees, in the coordinates of extended drawing (X right,
/// Y down, Z away from the viewer; docs/CAMERA.md). The defaults are the
/// default camera: what it films looks exactly like without a camera.
struct CameraSettings {
    double x = 0.0;
    double y = 0.0;
    double z = -1024.0;
    /// Turned like objects (X, then Y, then Z); unturned it looks along +Z.
    /// While the target is used, X and Y rotation are ignored and the Z
    /// rotation rolls the camera around its viewing direction.
    double rotationX = 0.0;
    double rotationY = 0.0;
    double rotationZ = 0.0;
    /// Distance at which one pixel of an object appears as one pixel on
    /// screen. The angle of view follows from it and the project width.
    double focalLength = 1024.0;
    double zoom = 1.0; ///< multiplies the focal length (1 = 100%)
    bool useTarget = false; ///< look at (targetX, targetY, targetZ) instead of using X/Y rotation
    double targetX = 0.0;
    double targetY = 0.0;
    double targetZ = 0.0;
    /// Number of layers below the camera it films; 0 = all below (Phase 4 rules).
    int targetLayers = 0;

    friend bool operator==(const CameraSettings&, const CameraSettings&) = default;
};

/// Linear fades in whole frames (opacity for visuals, volume for audio).
struct Fade {
    std::int64_t inFrames = 0;
    std::int64_t outFrames = 0;
    friend bool operator==(const Fade&, const Fade&) = default;
};

enum class TextAlign { Left, Center, Right };

/// Colours are 0xAARRGGBB.
/// 文字の装飾 (AviUtl's list). Custom uses the outline / shadow / fill
/// values of TextStyle as they are; the presets derive them from the font
/// size (so they keep their proportions when the size changes) with
/// TextStyle::outlineColor as the one 影・縁色. See resolvedTextStyle.
enum class TextDecoration {
    Custom,          ///< カスタム: the values below
    Plain,           ///< 標準文字
    Shadow,          ///< 影付き文字
    ShadowLight,     ///< 影付き文字(薄): half transparent shadow
    Outline,         ///< 縁取り文字
    OutlineThin,     ///< 縁取り文字(細)
    OutlineOnly,     ///< 縁のみ: the outline without the letters' fill
    OutlineOnlyThin, ///< 縁のみ(細)
};
inline constexpr int kTextDecorationCount = 8;
/// Preset sizes as a fraction of the font size.
inline constexpr double kDecorationOutline = 0.07;
inline constexpr double kDecorationOutlineThin = 0.035;
inline constexpr double kDecorationShadowOffset = 0.06;
[[nodiscard]] const char* toString(TextDecoration d) noexcept;
[[nodiscard]] std::optional<TextDecoration> textDecorationFromString(std::string_view s) noexcept;

struct TextStyle {
    std::string fontFamily = "Yu Gothic UI";
    double fontSize = 72.0; ///< project pixels
    bool bold = true;
    bool italic = false;
    std::uint32_t color = 0xFFFFFFFF;
    TextAlign align = TextAlign::Center;
    double lineSpacing = 1.2;   ///< multiple of the font's line height
    double letterSpacing = 0.0; ///< extra project pixels between characters
    bool outline = true;
    std::uint32_t outlineColor = 0xFF000000;
    double outlineWidth = 6.0;
    bool shadow = false;
    std::uint32_t shadowColor = 0xA0000000;
    double shadowOffsetX = 4.0;
    double shadowOffsetY = 4.0;
    double shadowBlur = 6.0;
    bool background = false;
    std::uint32_t backgroundColor = 0x99000000;
    double backgroundPadding = 16.0;
    /// 自動スクロール: over the object's length the text moves up from just
    /// below the frame to just above it (credits), around its placed position.
    bool autoScroll = false;
    TextDecoration decoration = TextDecoration::Custom; ///< 文字の装飾
    bool fill = true; ///< the letters are filled (false: outline only)

    friend bool operator==(const TextStyle&, const TextStyle&) = default;
};

/// The style as drawn: for a preset decoration, its outline, shadow and fill
/// (from the font size and outlineColor); Custom unchanged. Background,
/// colours of the letters, spacing etc. are never changed.
[[nodiscard]] TextStyle resolvedTextStyle(const TextStyle& style);

/// シーンチェンジ at the start of a clip: over its first `duration` frames the
/// picture switches from what the previous clip on the same track shows
/// (continued past its end; nothing if there is a gap) to this clip.
/// `effect` is an instance of a Transition-target effect (see Effect.h).
struct Transition {
    Effect effect;
    std::int64_t duration = 15; ///< frames, >= 1 (limited to the clip's length when drawn)

    friend bool operator==(const Transition&, const Transition&) = default;
};

/// One object on the timeline.
///
/// Timeline position and length are integer frames of the project frame
/// rate (RenderSettings::frameRate). The position inside the source file is
/// kept separately in exact engine time (sourceIn), so "edit time" and
/// "source time" are never confused.
/// パスに沿って移動: the object's position follows the outline of a shape
/// object (シェイプ, its first copy, untrimmed).
struct PathFollow {
    std::optional<ClipId> path; ///< the shape object; none = off
    double progress = 0.0;      ///< 0..100 % of the outline's length (animatable "pathProgress")
    bool orient = false;        ///< turn the object along the path (adds the path's direction)

    friend bool operator==(const PathFollow&, const PathFollow&) = default;
};

/// One tracked position (モーショントラッキング), in the video's display pixels.
struct TrackPoint {
    double x = 0.0;
    double y = 0.0;
    double confidence = 1.0; ///< 0..1 (normalised correlation of the match)

    friend bool operator==(const TrackPoint&, const TrackPoint&) = default;
};

/// A tracked feature of a video object: where it is at each analysed frame.
struct MotionTrack {
    Uuid id;
    std::string name;
    int patternSize = 40;  ///< side of the matched square, video pixels
    int searchSize = 120;  ///< side of the square searched around the expected place
    std::map<std::int64_t, TrackPoint> points; ///< by clip-relative frame

    friend bool operator==(const MotionTrack&, const MotionTrack&) = default;
};

struct Clip {
    ClipId id;
    ClipKind kind = ClipKind::Video;
    std::string name;
    std::optional<AssetId> asset; ///< none for text
    std::int64_t start = 0;       ///< timeline frame of the first frame
    std::int64_t duration = 1;    ///< in frames, >= 1
    Time sourceIn;                ///< source time shown at `start`
    std::optional<LinkId> link;   ///< clips sharing a link move/trim/split together (video + its audio)
    bool enabled = true;
    std::string text;             ///< text objects
    TextStyle textStyle;          ///< text objects
    Transform transform;          ///< visual objects
    RenderMode renderMode = RenderMode::Standard; ///< visual objects
    BlendMode blendMode = BlendMode::Normal;      ///< visual objects (合成モード)
    TrackMatte trackMatte = TrackMatte::None;     ///< visual objects: the track above as a matte
    bool matteKeepSource = false;                 ///< the matte object is drawn as well
    /// Extended objects: never filmed by a camera control object, even inside
    /// its target layers (drawn with the default camera instead).
    bool cameraExcluded = false;
    CameraSettings camera;        ///< camera control objects (on/off is `enabled`)
    Fade fade;
    double volume = 1.0;          ///< audio objects, linear gain 0..4 (used from Phase 6)
    std::vector<Effect> effects;  ///< processed first to last, after the object is drawn at its size
    std::optional<Transition> transitionIn; ///< visual objects: シーンチェンジ into this clip
    /// Custom objects: what draws them, an effect-like instance of a
    /// generator (EffectTarget::Generator). Its numbers can have keyframes
    /// ("effect.<id>.<key>" like effect parameters).
    std::optional<Effect> generator;
    /// Keyframed values by path ("transform.x", "volume", ...; see Animate.h).
    /// While a value has keyframes they replace the plain field above.
    std::map<std::string, Animation> animations;
    /// 親子関係: placed in the coordinates of this object (its position,
    /// rotation and scale apply to this one). Visual objects only.
    std::optional<ClipId> parent;
    PathFollow pathFollow; ///< visual objects
    /// エクスプレッション: Lua expressions by animatable path; the result
    /// replaces the value (keyframes give `value`). See docs/EXPRESSIONS.md.
    std::map<std::string, std::string> expressions;
    /// モーショントラッキング results (video objects). docs/TRACKING.md.
    std::vector<MotionTrack> motionTracks;

    [[nodiscard]] std::int64_t end() const noexcept { return start + duration; } ///< exclusive
    friend bool operator==(const Clip&, const Clip&) = default;
};

struct Track {
    TrackId id;
    TrackKind kind = TrackKind::Video;
    std::string name;
    bool locked = false;  ///< no edits to its clips
    bool visible = true;  ///< video: rendered or not
    bool muted = false;   ///< audio: heard or not
    double volume = 1.0;  ///< audio: linear gain 0..4, multiplied with each clip's volume
    std::vector<Clip> clips; ///< sorted by start, never overlapping

    friend bool operator==(const Track&, const Track&) = default;
};

struct ClipLocation {
    std::size_t track = 0;
    std::size_t index = 0;
};

/// Tracks are listed top to bottom as shown in the UI. For compositing,
/// a video track further down the list is drawn on top (AviUtl layer order).
struct Timeline {
    std::vector<Track> tracks;

    [[nodiscard]] const Track* findTrack(const TrackId& id) const;
    [[nodiscard]] Track* findTrack(const TrackId& id);
    [[nodiscard]] std::optional<std::size_t> trackIndex(const TrackId& id) const;
    [[nodiscard]] std::optional<ClipLocation> locate(const ClipId& id) const;
    [[nodiscard]] const Clip* findClip(const ClipId& id) const;
    /// Exclusive end frame of the last clip (0 when empty).
    [[nodiscard]] std::int64_t endFrame() const;
    [[nodiscard]] std::size_t clipCount() const;

    friend bool operator==(const Timeline&, const Timeline&) = default;
};

struct RenderSettings {
    int width = 1920;
    int height = 1080;
    FrameRate frameRate = FrameRate::fps30();
    int sampleRate = 48000;

    friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
};

struct Scene {
    SceneId id;
    std::string name;
    Timeline timeline;
};

/// Everything a project file contains, as plain copyable data.
struct ProjectData {
    RenderSettings settings;
    std::vector<MediaAsset> assets;
    std::vector<Scene> scenes; ///< at least one; scenes[0] is the main scene
};

/// The document being edited. Owns the media library and the scenes.
class Project {
public:
    Project();
    Project(const Project&) = delete;
    Project& operator=(const Project&) = delete;

    RenderSettings settings;

    [[nodiscard]] MediaLibrary& assets() noexcept { return m_assets; }
    [[nodiscard]] const MediaLibrary& assets() const noexcept { return m_assets; }
    [[nodiscard]] Scene& mainScene() noexcept { return m_scenes.front(); }
    [[nodiscard]] const Scene& mainScene() const noexcept { return m_scenes.front(); }
    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept { return m_scenes; }
    [[nodiscard]] Scene* findScene(const SceneId& id);

    /// Empty project: default settings, no assets, one scene with default tracks.
    void reset();
    /// Replaces the whole content (used when opening a file).
    void assign(ProjectData data);

private:
    MediaLibrary m_assets;
    std::vector<Scene> m_scenes;
};

/// New empty track with a fresh id.
[[nodiscard]] Track makeTrack(TrackKind kind, std::string name);

/// Two video and two audio tracks named like "映像 1" / "音声 1".
[[nodiscard]] Timeline defaultTimeline();
[[nodiscard]] std::string defaultTrackName(TrackKind kind, int number);

/// True if any clip in any scene references the asset.
[[nodiscard]] bool isAssetUsed(const Project& project, const AssetId& id);

[[nodiscard]] const char* toString(TrackKind kind) noexcept;
[[nodiscard]] const char* toString(ClipKind kind) noexcept;
[[nodiscard]] std::optional<TrackKind> trackKindFromString(std::string_view s) noexcept;
[[nodiscard]] std::optional<ClipKind> clipKindFromString(std::string_view s) noexcept;

} // namespace destiny::model
