#pragma once

// モーショントラッキング: follows a small feature (a square "pattern") of a
// video from frame to frame by normalised cross-correlation, and maps the
// result to project coordinates so other objects can follow it.
// Pure computation: decoding and threads belong to the caller. docs/TRACKING.md.

#include "destiny/core/Image.h"
#include "destiny/model/Project.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace destiny::render {

struct TrackerSettings {
    int patternSize = 40;        ///< side of the matched square, video pixels
    int searchSize = 120;        ///< side of the square searched around the expected place
    double minConfidence = 0.6;  ///< below this the feature counts as lost
};

/// Follows one point. Feed the frames in order (forward or backward).
class PointTracker {
public:
    /// The pattern is taken from `first` around (x, y) (video pixels).
    PointTracker(const RgbaImage& first, double x, double y, TrackerSettings settings);

    struct Step {
        model::TrackPoint point;
        bool lost = false; ///< confidence below the minimum (point is the best guess)
    };
    [[nodiscard]] Step next(const RgbaImage& frame);

    /// The pattern has (almost) no detail: tracking it cannot work well.
    [[nodiscard]] bool featureless() const noexcept { return m_featureless; }

private:
    struct Patch {
        std::vector<float> v; ///< mean removed
        double norm = 0;      ///< sqrt of the sum of squares
    };
    [[nodiscard]] Patch patchAt(const std::vector<float>& luma, int w, int h, double cx, double cy) const;

    TrackerSettings m_s;
    Patch m_first;
    Patch m_last;
    double m_x = 0, m_y = 0;
    double m_vx = 0, m_vy = 0;
    bool m_featureless = false;
};

/// Luma (0..1) of an image, row by row.
[[nodiscard]] std::vector<float> lumaOf(const RgbaImage& img);

/// Where a tracked point of a video object is on screen at its local frame:
/// project pixels from the frame centre (through the object's placement, its
/// parent, scale and rotation). Nothing for objects without a known picture size.
[[nodiscard]] std::optional<std::array<double, 2>> trackedPosition(const model::Project& project,
                                                                    const model::Clip& clip, std::int64_t localFrame,
                                                                    const model::TrackPoint& point);

struct TrackKey {
    std::int64_t frame = 0; ///< the target's local frame
    double x = 0;
    double y = 0;
};
/// The target's X / Y (its own values, so through its parent) at every
/// tracked frame of `track` that falls within the target. `keepOffset`: the
/// target stays where it is at the first of those frames and moves with the
/// feature from there; otherwise it goes onto the feature. Empty with
/// `error` set when it cannot be applied.
[[nodiscard]] std::vector<TrackKey> trackToTarget(const model::Project& project, const model::Clip& source,
                                                  const model::MotionTrack& track, const model::Clip& target,
                                                  bool keepOffset, std::string* error = nullptr);

/// The value of a point parameter of an effect on the tracked video itself
/// (e.g. 部分ぼかし's centre) at every tracked frame: object pixels from the
/// picture's centre, so it follows the feature wherever the video is placed.
/// `keepOffset`: keeps the point's current offset from the feature at the
/// first tracked frame. `frame` of the keys is the video's local frame.
[[nodiscard]] std::vector<TrackKey> trackToEffectPoint(const model::Project& project, const model::Clip& video,
                                                       const model::MotionTrack& track, const Uuid& effect,
                                                       const std::string& key, bool keepOffset,
                                                       std::string* error = nullptr);

} // namespace destiny::render
