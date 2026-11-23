#pragma once

#ifndef Q_MOC_RUN
#include "destiny/media/MediaWriter.h"
#include "destiny/model/Project.h"
#endif

#include <QObject>
#include <QString>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace destiny::ui {

struct ExportOptions {
    QString path;              ///< final .mp4 file
    int width = 1920;          ///< even; same aspect ratio as the project
    int height = 1080;
    int videoBitrateKbps = 12000;
    int audioBitrateKbps = 192;
    std::string encoder;       ///< empty = automatic
    /// Used whenever NVENC ends up encoding (chosen, or first in automatic mode).
    media::NvencSettings nvenc;
    bool audio = true;
    std::int64_t startFrame = 0; ///< range [startFrame, endFrame) of the timeline (project frames)
    std::int64_t endFrame = 0;
    /// Output frame rate; empty = the project's. Another rate samples the
    /// timeline: each output frame shows the project frame at its start time
    /// (higher rates repeat frames, lower rates skip frames; sound is exact).
    std::optional<FrameRate> frameRate;
};

/// Output frames for a range of project frames at `outRate` (covers the whole range).
[[nodiscard]] std::int64_t outputFrameCount(std::int64_t projectFrames, const FrameRate& projectRate,
                                            const FrameRate& outRate);
/// Project frame shown in output frame `outFrame` (relative to the range start).
[[nodiscard]] std::int64_t projectFrameFor(std::int64_t outFrame, const FrameRate& projectRate, const FrameRate& outRate);

/// Frames of the timeline that contain something (0 .. last clip end).
[[nodiscard]] std::int64_t exportLength(const model::Project& project);

/// Media that would make the export wrong (missing, broken or still being
/// analysed) and is used by the timeline; empty when the export can start.
[[nodiscard]] QString exportBlockers(const model::Project& project);

/// Renders the timeline to an MP4 file on a worker thread.
///
/// The project is copied when the export starts, so editing can continue
/// meanwhile. Frames are drawn by the same FrameRenderer as the preview and
/// the sound is mixed by the same code as playback, so the file matches what
/// was previewed. The file is written under a temporary name and renamed when
/// complete: a cancelled or failed export never leaves a broken file behind.
class Exporter final : public QObject {
    Q_OBJECT

public:
    explicit Exporter(QObject* parent = nullptr);
    ~Exporter() override; ///< cancels and waits

    /// Returns an error message (and does nothing) when it cannot start.
    QString start(const model::Project& project, const ExportOptions& options);
    void cancel();
    [[nodiscard]] bool isRunning() const noexcept { return m_running; }

signals:
    void progress(qint64 framesDone, qint64 framesTotal, double framesPerSecond);
    /// ok: the file is complete. Otherwise message says why (or it was cancelled).
    void finished(bool ok, bool cancelled, const QString& message, const QString& encoder);

private:
    void run(std::shared_ptr<model::ProjectData> data, ExportOptions options);

    std::thread m_thread;
    std::atomic<bool> m_cancel{false};
    std::atomic<bool> m_running{false};
};

} // namespace destiny::ui
