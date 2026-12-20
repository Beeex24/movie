#pragma once

// Runs モーショントラッキング on its own thread with its own decoder, so
// the preview and playback are never slowed down. The window polls it.

#include "destiny/core/Time.h"
#include "destiny/model/Project.h"
#include "destiny/render/MotionTracker.h"

#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace destiny::ui {

class MotionTrackingJob {
public:
    struct Input {
        std::filesystem::path path;   ///< the video file
        Time sourceIn;                ///< source time of the clip's local frame 0
        FrameRate rate = FrameRate::fps30();
        std::int64_t startFrame = 0;  ///< clip-local frame where the point is given
        std::int64_t endFrame = 0;    ///< last frame to track (inclusive; < start: backward)
        double x = 0;                 ///< the point at startFrame (video pixels)
        double y = 0;
        render::TrackerSettings settings;
    };
    struct State {
        std::map<std::int64_t, model::TrackPoint> points;
        std::int64_t done = 0;  ///< frames handled
        std::int64_t total = 0;
        bool finished = false;
        bool cancelled = false;
        std::optional<std::int64_t> lostAt; ///< frame where the feature was lost
        double lostConfidence = 0;
        bool featureless = false;
        std::string error;
    };

    explicit MotionTrackingJob(Input input);
    ~MotionTrackingJob(); ///< cancels and waits
    MotionTrackingJob(const MotionTrackingJob&) = delete;
    MotionTrackingJob& operator=(const MotionTrackingJob&) = delete;

    void cancel() noexcept { m_cancel = true; }
    [[nodiscard]] State state() const;
    /// Blocks until the thread ends (tests).
    void wait();

private:
    void run();

    Input m_input;
    std::atomic<bool> m_cancel{false};
    mutable std::mutex m_mutex;
    State m_state;
    std::thread m_thread;
};

} // namespace destiny::ui
