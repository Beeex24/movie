#pragma once

#include "destiny/model/Project.h"

#include <functional>
#include <string>
#include <vector>

namespace destiny::model {

/// Information edit operations need from outside the timeline.
struct EditContext {
    FrameRate frameRate = FrameRate::fps30();
    /// Length of an asset's media; nullopt when unknown or unlimited.
    std::function<std::optional<Time>(const AssetId&)> assetDuration;
};

/// Outcome of an edit. On failure the timeline is left completely unchanged
/// and `error` is a user-facing message.
struct EditResult {
    bool ok = true;
    std::string error;

    static EditResult success() { return {}; }
    static EditResult failure(std::string message) { return {false, std::move(message)}; }
    explicit operator bool() const noexcept { return ok; }
};

/// A clip together with the track it came from (clipboard / drag payload).
struct ClipOnTrack {
    Clip clip;
    TrackId track;
};

/// Rules every timeline satisfies after any successful edit:
///   - clips on a track are sorted, do not overlap, start >= 0, duration >= 1
///   - a clip's kind matches its track's kind
///   - media clips never extend past the end of their source
///   - clips on locked tracks are never modified
struct EffectPreset;

namespace edit {

// ---- clips ------------------------------------------------------------------
EditResult insertClip(Timeline& tl, const TrackId& track, Clip clip, const EditContext& ctx);

/// Moves clips by `deltaFrames`. Clips whose track kind is `trackKind` are
/// additionally moved `trackDelta` tracks down (counted among tracks of that
/// kind); other clips (e.g. the linked audio of a video clip) keep their track.
EditResult moveClips(Timeline& tl, const std::vector<ClipId>& ids, std::int64_t deltaFrames, int trackDelta,
                     TrackKind trackKind);

/// Moves the clip's start (its end stays put), adjusting the source in-point.
EditResult trimStart(Timeline& tl, const ClipId& id, std::int64_t newStart, const EditContext& ctx);
/// Moves the clip's end (exclusive).
EditResult trimEnd(Timeline& tl, const ClipId& id, std::int64_t newEnd, const EditContext& ctx);

/// Splits every listed clip that strictly contains `frame`. The left part keeps
/// the id; right parts get new ids (returned in `created`). Linked clips split
/// together stay linked to each other.
EditResult splitClips(Timeline& tl, const std::vector<ClipId>& ids, std::int64_t frame, const EditContext& ctx,
                      std::vector<ClipId>* created = nullptr);

EditResult deleteClips(Timeline& tl, const std::vector<ClipId>& ids);

/// Inserts copies (new ids, links remapped) on their original tracks so that
/// the earliest one starts at `atFrame`.
EditResult pasteClips(Timeline& tl, const std::vector<ClipOnTrack>& clips, std::int64_t atFrame,
                      const EditContext& ctx, std::vector<ClipId>* created = nullptr);

// ---- object properties ----------------------------------------------------------
/// Scale must be in (0, 100], opacity in [0, 1], all values finite.
EditResult setTransform(Timeline& tl, const ClipId& id, const Transform& transform);
/// Switches between standard and extended (3D) drawing. Visual objects only.
/// Every placement value (and its keyframes) is kept: values shared by both
/// modes stay in effect, the 3D values return when switching back.
EditResult setRenderMode(Timeline& tl, const ClipId& id, RenderMode mode);
/// 合成モード of a visual object.
EditResult setBlendMode(Timeline& tl, const ClipId& id, BlendMode mode);
/// トラックマット of a visual object (`keepSource`: the matte object stays visible).
EditResult setTrackMatte(Timeline& tl, const ClipId& id, TrackMatte matte, bool keepSource);
/// 親子関係: `parent` none removes it. Refused for itself, for objects
/// without a placement and when the parent is (indirectly) a child of `id`.
EditResult setParent(Timeline& tl, const ClipId& id, std::optional<ClipId> parent);
/// True when `candidate` is `id` or one of its descendants (it cannot be its parent).
[[nodiscard]] bool wouldCycle(const Timeline& tl, const ClipId& id, const ClipId& candidate);
/// パスに沿って移動: `follow.path` must be a shape object (or none).
EditResult setPathFollow(Timeline& tl, const ClipId& id, const PathFollow& follow);
/// エクスプレッション of an animatable value; empty code removes it.
EditResult setExpression(Timeline& tl, const ClipId& id, const std::string& path, const std::string& code);
/// Adds or replaces (same id) a tracked feature of a video object. Points
/// must lie within the clip and have finite values, sizes 4..1000.
EditResult setMotionTrack(Timeline& tl, const ClipId& clip, const MotionTrack& track);
EditResult removeMotionTrack(Timeline& tl, const ClipId& clip, const Uuid& track);
/// The checks of setMotionTrack (used when validating loaded files); empty when fine.
[[nodiscard]] std::string checkMotionTrackForLoad(const Clip& clip, const MotionTrack& track);
/// A Null object (ヌルオブジェクト) of `duration` frames: a placement that is never drawn.
[[nodiscard]] Clip makeNullClip(std::int64_t duration);
/// Visual objects: excluded from (or included in) camera control.
EditResult setCameraExcluded(Timeline& tl, const ClipId& id, bool excluded);
/// Camera control objects only. Values must pass checkCamera.
EditResult setCamera(Timeline& tl, const ClipId& id, const CameraSettings& camera);
inline constexpr double kMinFocalLength = 1.0;
inline constexpr double kMaxFocalLength = 100000.0;
inline constexpr double kMinCameraZoom = 0.01;
inline constexpr double kMaxCameraZoom = 100.0;
inline constexpr int kMaxCameraTargetLayers = 1000;
/// Empty when valid: positions/angles finite within ±1e6, focal length in
/// [1, 100000], zoom in [0.01, 100], target layers in [0, 1000].
[[nodiscard]] std::string checkCamera(const CameraSettings& camera);
/// Empty when the placement is valid (finite, scales in (0, 100], opacity
/// in [0, 1], positions and angles within ±1e6); otherwise the reason.
[[nodiscard]] std::string checkTransform(const Transform& transform);
/// Fades must fit inside the clip (in + out <= duration).
EditResult setFade(Timeline& tl, const ClipId& id, const Fade& fade);
/// Text objects only. Font size in (0, 2000], spacing/outline within sane ranges.
EditResult setText(Timeline& tl, const ClipId& id, const std::string& text, const TextStyle& style);
/// Audio objects only. Linear gain in [0, 4].
EditResult setVolume(Timeline& tl, const ClipId& id, double volume);
EditResult setClipEnabled(Timeline& tl, const ClipId& id, bool enabled);

// ---- effects (see EffectChain.h for the rules; these find the clip and ----
// ---- refuse locked tracks) -------------------------------------------------
EditResult addEffect(Timeline& tl, const ClipId& clip, Effect effect, std::size_t index);
EditResult removeEffect(Timeline& tl, const ClipId& clip, const EffectId& effect);
/// Copy placed right after the original; `created` receives the copy's id.
EditResult duplicateEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, EffectId* created = nullptr);
EditResult moveEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, std::size_t newIndex);
EditResult setEffectEnabled(Timeline& tl, const ClipId& clip, const EffectId& effect, bool enabled);
/// Numeric value (Point components: "key.x" / "key.y").
EditResult setEffectParam(Timeline& tl, const ClipId& clip, const EffectId& effect, const std::string& key,
                          double value);
EditResult setEffectText(Timeline& tl, const ClipId& clip, const EffectId& effect, const std::string& key,
                         std::string value);
/// Every parameter back to its default; keyframes removed.
EditResult resetEffect(Timeline& tl, const ClipId& clip, const EffectId& effect);
EditResult renameEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, std::string name);
EditResult applyEffectPreset(Timeline& tl, const ClipId& clip, const EffectId& effect, const EffectPreset& preset);

// ---- シーンチェンジ (Clip::transitionIn) ----
/// Sets (or with nullopt removes) the transition into a visual clip. The
/// effect must be a known Transition-target effect; 1 <= duration <= clip length.
EditResult setTransition(Timeline& tl, const ClipId& clip, std::optional<Transition> transition);
EditResult setTransitionDuration(Timeline& tl, const ClipId& clip, std::int64_t frames);
/// A numeric value of the transition (range-checked like effect parameters).
EditResult setTransitionParam(Timeline& tl, const ClipId& clip, const std::string& key, double value);

// ---- custom objects (カスタムオブジェクト) ----------------------------------------
/// Sets what draws a custom object: a new generator of `type` (an
/// EffectTarget::Generator descriptor, e.g. "custom.focusLines" or a script)
/// with default values. Keyframes of the old generator go with it.
EditResult setGenerator(Timeline& tl, const ClipId& clip, const std::string& type);
/// A value of the generator outside keyframes (Number, Integer, Bool, Choice,
/// Color: range-checked like effect parameters).
EditResult setGeneratorParam(Timeline& tl, const ClipId& clip, const std::string& key, double value);
EditResult setGeneratorText(Timeline& tl, const ClipId& clip, const std::string& key, std::string value);
/// A new custom object of `type` (not inserted), `duration` frames long.
[[nodiscard]] std::optional<Clip> makeCustomClip(const std::string& type, std::int64_t duration);

// ---- tracks -----------------------------------------------------------------
EditResult addTrack(Timeline& tl, TrackKind kind, std::size_t index, std::string name,
                    TrackId* created = nullptr);
/// Removes a track and its clips. The last track of a kind cannot be removed.
EditResult removeTrack(Timeline& tl, const TrackId& id);
EditResult renameTrack(Timeline& tl, const TrackId& id, std::string name);
EditResult setTrackLocked(Timeline& tl, const TrackId& id, bool locked);
EditResult setTrackVisible(Timeline& tl, const TrackId& id, bool visible);
EditResult setTrackMuted(Timeline& tl, const TrackId& id, bool muted);
/// Audio tracks only. Linear gain in [0, 4].
EditResult setTrackVolume(Timeline& tl, const TrackId& id, double volume);

} // namespace edit

// ---- helpers -----------------------------------------------------------------

/// Adds every clip linked to one of `ids` (selection expansion).
[[nodiscard]] std::vector<ClipId> withLinkedClips(const Timeline& tl, const std::vector<ClipId>& ids);

/// Copies of the listed clips with their tracks, ordered by start.
[[nodiscard]] std::vector<ClipOnTrack> copyClips(const Timeline& tl, const std::vector<ClipId>& ids);

/// Number of whole frames needed to show `duration` (rounded up, >= 1).
[[nodiscard]] std::int64_t framesForDuration(Time duration, const FrameRate& rate);

/// Builds a clip for an asset (length = whole source, or `stillFrames` for
/// images). Fails for assets that are not analysed yet.
[[nodiscard]] std::optional<Clip> makeClipForAsset(const MediaAsset& asset, ClipKind kind, std::int64_t start,
                                                   const FrameRate& rate, std::int64_t stillFrames);

/// Candidate frames to snap to: 0, the playhead and all clip edges except
/// those of `excluded` clips.
[[nodiscard]] std::vector<std::int64_t> snapPoints(const Timeline& tl, const std::vector<ClipId>& excluded,
                                                   std::int64_t playhead);
/// Returns the closest point within `threshold` frames, else `frame`.
[[nodiscard]] std::int64_t snapFrame(std::int64_t frame, const std::vector<std::int64_t>& points,
                                     std::int64_t threshold);

/// Opacity multiplier of the fades at `frame` (1 = no fade). The first frame
/// of a fade-in and the last frame of a fade-out are fully transparent.
[[nodiscard]] double fadeFactor(const Clip& clip, std::int64_t frame);

/// Checks all invariants (used by tests and by project loading).
[[nodiscard]] EditResult validateTimeline(const Timeline& tl);

} // namespace destiny::model
