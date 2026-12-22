#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QDialog>

#include <memory>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

namespace destiny::media {
class VideoDecoder;
}

namespace destiny::ui {

class AppSession;
class MotionTrackingJob;
class TrackView;

/// モーショントラッキング of one video object: place a point on a frame,
/// track it forward or backward (on its own thread; the preview stays
/// responsive), then apply the result to another object's position.
/// Results are kept in the video object (saved with the project).
class MotionTrackingDialog final : public QDialog {
    Q_OBJECT

public:
    MotionTrackingDialog(AppSession& session, model::ClipId clip, QWidget* parent = nullptr);
    ~MotionTrackingDialog() override;

    // For tests and scripting the same steps as the buttons.
    void showFrame(std::int64_t localFrame);
    void placePoint(double x, double y);
    bool startTracking(bool forward);
    [[nodiscard]] bool tracking() const noexcept { return static_cast<bool>(m_job); }
    void waitForTracking(); ///< blocks until the job ends, then takes its result
    bool applyTo(const model::ClipId& target, bool keepOffset);
    /// Applies to a point of an effect on this video (e.g. 部分ぼかし's centre).
    bool applyToEffectPoint(const Uuid& effect, const std::string& key, bool keepOffset);
    [[nodiscard]] QString status() const;
    [[nodiscard]] std::optional<model::MotionTrack> currentTrack() const;

private:
    void reloadTracks();
    void poll();
    void finishJob();
    void refreshView();
    void setStatus(const QString& text, bool warning = false);
    [[nodiscard]] const model::Clip* clip() const;

    AppSession& m_session;
    model::ClipId m_clipId;
    std::unique_ptr<media::VideoDecoder> m_decoder;
    std::unique_ptr<MotionTrackingJob> m_job;
    bool m_jobForward = true;
    std::int64_t m_jobStart = 0;
    model::MotionTrack m_track; ///< the shown track (saved once something is tracked)
    std::int64_t m_frame = 0;
    std::optional<QPointF> m_pending; ///< a point placed at m_frame, not tracked yet

    TrackView* m_view = nullptr;
    QComboBox* m_tracks = nullptr;
    QPushButton* m_newTrack = nullptr;
    QPushButton* m_deleteTrack = nullptr;
    QSlider* m_slider = nullptr;
    QLabel* m_frameLabel = nullptr;
    QSpinBox* m_pattern = nullptr;
    QSpinBox* m_search = nullptr;
    QSpinBox* m_confidence = nullptr;
    QPushButton* m_forward = nullptr;
    QPushButton* m_backward = nullptr;
    QPushButton* m_stop = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_status = nullptr;
    QComboBox* m_target = nullptr;
    QCheckBox* m_keepOffset = nullptr;
    QPushButton* m_apply = nullptr;
    QTimer* m_timer = nullptr;
};

} // namespace destiny::ui
