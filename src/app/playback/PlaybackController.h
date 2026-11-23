#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <cstdint>
#include <memory>

namespace destiny::ui {

class AppSession;
class AudioEngine;

/// Plays the timeline by moving the playhead in real time.
///
/// Clock: when an audio device is available the playhead follows the audio
/// actually played (AudioEngine::positionSamples) — the video follows the
/// sound, so they stay in sync. Without a device it falls back to a monotonic
/// wall clock. Either way the frame is computed from the clock (start +
/// elapsed, integer arithmetic), never accumulated, so it does not drift; if
/// rendering cannot keep up, frames are skipped rather than slowing the clock.
///
///   play  : from the playhead (from 0 if it is at the end)
///   pause : stays where it is
///   stop  : goes back to where playback started
/// Playback stops at the end of the last clip. Moving the playhead while
/// playing (scrubbing, frame step) continues from the new position.
class PlaybackController final : public QObject {
    Q_OBJECT

public:
    explicit PlaybackController(AppSession& session);
    ~PlaybackController() override;

    [[nodiscard]] AudioEngine& audio() noexcept { return *m_audio; }
    /// True while the current playback is driven by the audio clock.
    [[nodiscard]] bool usingAudioClock() const noexcept { return m_audioClock; }

    [[nodiscard]] bool isPlaying() const noexcept { return m_playing; }
    void play();
    void pause();
    void togglePlay();
    void stop();

signals:
    void playingChanged(bool playing);

private:
    void tick();
    void onPlayheadChanged(qint64 frame);
    void restartClock(std::int64_t fromFrame);
    void updateAudioTimeline();

    AppSession& m_session;
    QTimer m_timer;
    QElapsedTimer m_clock;
    bool m_playing = false;
    bool m_moving = false; ///< true while this class moves the playhead
    std::int64_t m_clockStartFrame = 0;
    std::int64_t m_playStartFrame = 0;
    std::unique_ptr<AudioEngine> m_audio;
    bool m_audioClock = false;
    bool m_audioWarned = false;
};

} // namespace destiny::ui
