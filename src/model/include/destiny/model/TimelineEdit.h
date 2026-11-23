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
/// Fades must fit inside the clip (in + out <= duration).
EditResult setFade(Timeline& tl, const ClipId& id, const Fade& fade);
/// Text objects only. Font size in (0, 2000], spacing/outline within sane ranges.
EditResult setText(Timeline& tl, const ClipId& id, const std::string& text, const TextStyle& style);
/// Audio objects only. Linear gain in [0, 4].
EditResult setVolume(Timeline& tl, const ClipId& id, double volume);
EditResult setClipEnabled(Timeline& tl, const ClipId& id, bool enabled);

// ---- effects -----------------------------------------------------------------
/// Inserts `effect` into the clip's stack at `index` (clamped; size() = last).
/// The type must be known and suit the clip (visual vs audio); missing
/// parameters get defaults, out-of-range values are rejected.
EditResult addEffect(Timeline& tl, const ClipId& clip, Effect effect, std::size_t index);
EditResult removeEffect(Timeline& tl, const ClipId& clip, const EffectId& effect);
/// Moves the effect to position `newIndex` (clamped) in the stack.
EditResult moveEffect(Timeline& tl, const ClipId& clip, const EffectId& effect, std::size_t newIndex);
EditResult setEffectEnabled(Timeline& tl, const ClipId& clip, const EffectId& effect, bool enabled);
/// Known effect types only; the value must be finite and within the
/// parameter's range (booleans: 0 or 1).
EditResult setEffectParam(Timeline& tl, const ClipId& clip, const EffectId& effect, const std::string& key,
                          double value);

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
