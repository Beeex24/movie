#include "PlaybackController.h"

#include "AppSession.h"
#include "audio/AudioEngine.h"
#include "media/MediaLibraryModel.h"
#include "timeline/TimelineController.h"

#include "destiny/core/MulDiv.h"
#include "destiny/render/AudioPlan.h"

#include <algorithm>

namespace destiny::ui {

PlaybackController::PlaybackController(AppSession& session)
    : m_session(session), m_audio(std::make_unique<AudioEngine>())
{
    m_timer.setTimerType(Qt::PreciseTimer);
    // Poll faster than any supported frame rate; the clock decides the frame.
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, &PlaybackController::tick);
    connect(&session.timelineController(), &TimelineController::playheadChanged, this,
            &PlaybackController::onPlayheadChanged);
    connect(&session, &AppSession::projectReplaced, this, &PlaybackController::pause);
    connect(&session, &AppSession::settingsChanged, this, [this] {
        if (m_playing) {
            updateAudioTimeline();
            restartClock(m_session.timelineController().playhead()); // rates may have changed
        }
    });
    // Edits while playing are heard within the ring buffer length (~250 ms).
    auto refreshAudio = [this] {
        if (m_playing) {
            updateAudioTimeline();
        }
    };
    connect(&session, &AppSession::timelineChanged, this, refreshAudio);
    connect(&session.libraryModel(), &QAbstractItemModel::dataChanged, this, refreshAudio);
}

PlaybackController::~PlaybackController()
{
    m_audio->stop();
}

void PlaybackController::updateAudioTimeline()
{
    m_audio->setTimeline(std::make_shared<render::AudioTimeline>(render::buildAudioTimeline(m_session.project())));
}

void PlaybackController::play()
{
    if (m_playing) {
        return;
    }
    auto& tc = m_session.timelineController();
    const std::int64_t end = m_session.timeline().endFrame();
    if (end <= 0) {
        emit m_session.statusMessage(tr("タイムラインにクリップがありません"), 3000);
        return;
    }
    if (tc.playhead() >= end - 1) {
        m_moving = true;
        tc.setPlayhead(0);
        m_moving = false;
    }
    m_playStartFrame = tc.playhead();
    updateAudioTimeline();
    m_playing = true;
    restartClock(m_playStartFrame);
    m_timer.start();
    emit playingChanged(true);
}

void PlaybackController::pause()
{
    if (!m_playing) {
        return;
    }
    m_playing = false;
    m_timer.stop();
    m_audio->stop();
    m_audioClock = false;
    emit playingChanged(false);
}

void PlaybackController::togglePlay()
{
    m_playing ? pause() : play();
}

void PlaybackController::stop()
{
    const bool wasPlaying = m_playing;
    pause();
    if (wasPlaying || m_session.timelineController().playhead() != m_playStartFrame) {
        m_moving = true;
        m_session.timelineController().setPlayhead(m_playStartFrame);
        m_moving = false;
    }
}

void PlaybackController::restartClock(std::int64_t fromFrame)
{
    m_clockStartFrame = fromFrame;
    m_clock.restart();
    if (!m_playing) {
        return;
    }
    const int rate = m_session.project().settings.sampleRate;
    const auto t = frameToTime(fromFrame, m_session.frameRate()).value_or(Time::zero());
    const auto sample = timeToSample(t, rate).value_or(0);
    m_audioClock = m_audio->start(sample);
    if (!m_audioClock && !m_audioWarned) {
        m_audioWarned = true;
        emit m_session.statusMessage(
            tr("音声デバイスを使えないため、音声なしで再生します（%1）").arg(QString::fromStdString(m_audio->lastError())),
            6000);
    }
}

void PlaybackController::tick()
{
    const FrameRate& rate = m_session.frameRate();
    std::int64_t frame = 0;
    if (m_audioClock) {
        // The frame whose time contains the sample being heard.
        const auto t = sampleToTime(m_audio->positionSamples(), m_session.project().settings.sampleRate);
        frame = std::max(m_clockStartFrame, timeToFrame(t.value_or(Time::zero()), rate).value_or(m_clockStartFrame));
    } else {
        // frames = elapsed_ns * num / (1e9 * den)
        const auto divisor = mulDiv(1'000'000'000, rate.den(), 1, Rounding::Floor).value_or(1'000'000'000);
        frame = m_clockStartFrame + mulDiv(m_clock.nsecsElapsed(), rate.num(), divisor, Rounding::Floor).value_or(0);
    }
    const std::int64_t end = m_session.timeline().endFrame();
    const bool atEnd = frame >= end - 1;
    if (atEnd) {
        frame = std::max<std::int64_t>(0, end - 1);
    }
    m_moving = true;
    m_session.timelineController().setPlayhead(frame);
    m_moving = false;
    if (atEnd) {
        pause();
    }
}

void PlaybackController::onPlayheadChanged(qint64 frame)
{
    if (m_playing && !m_moving) {
        restartClock(frame); // the user moved the playhead: continue from there
    }
}

} // namespace destiny::ui
