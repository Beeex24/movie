#include "tracking/MotionTrackingJob.h"

#include "destiny/media/VideoDecoder.h"

#include <cstdlib>

namespace destiny::ui {

MotionTrackingJob::MotionTrackingJob(Input input) : m_input(std::move(input))
{
    m_state.total = std::abs(m_input.endFrame - m_input.startFrame) + 1;
    m_thread = std::thread([this] { run(); });
}

MotionTrackingJob::~MotionTrackingJob()
{
    cancel();
    wait();
}

void MotionTrackingJob::wait()
{
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

MotionTrackingJob::State MotionTrackingJob::state() const
{
    const std::lock_guard lock(m_mutex);
    return m_state;
}

void MotionTrackingJob::run()
{
    auto finish = [this](const std::string& error = {}) {
        const std::lock_guard lock(m_mutex);
        m_state.error = error;
        m_state.cancelled = m_cancel;
        m_state.finished = true;
    };
    std::string error;
    auto decoder = media::VideoDecoder::open(m_input.path, &error);
    if (!decoder) {
        finish(error.empty() ? "動画を開けません" : error);
        return;
    }
    auto frame = [&](std::int64_t local) -> std::optional<RgbaImage> {
        const auto offset = frameToTime(local, m_input.rate);
        if (!offset) {
            return std::nullopt;
        }
        return decoder->frameAt(m_input.sourceIn.checkedAdd(*offset).value_or(m_input.sourceIn), 0, 0, &error);
    };
    const auto first = frame(m_input.startFrame);
    if (!first) {
        finish(error.empty() ? "最初のフレームを読めません" : error);
        return;
    }
    render::PointTracker tracker(*first, m_input.x, m_input.y, m_input.settings);
    {
        const std::lock_guard lock(m_mutex);
        m_state.points[m_input.startFrame] = {m_input.x, m_input.y, 1.0};
        m_state.done = 1;
        m_state.featureless = tracker.featureless();
    }
    const std::int64_t step = m_input.endFrame >= m_input.startFrame ? 1 : -1;
    for (std::int64_t f = m_input.startFrame + step; step > 0 ? f <= m_input.endFrame : f >= m_input.endFrame;
         f += step) {
        if (m_cancel) {
            break;
        }
        const auto img = frame(f);
        if (!img) {
            finish(error.empty() ? "フレームを読めません" : error);
            return;
        }
        const auto s = tracker.next(*img);
        const std::lock_guard lock(m_mutex);
        ++m_state.done;
        if (s.lost) {
            m_state.lostAt = f;
            m_state.lostConfidence = s.point.confidence;
            break; // the last good point stays; the user moves the point and continues
        }
        m_state.points[f] = s.point;
    }
    finish();
}

} // namespace destiny::ui
