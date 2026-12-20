#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Animate.h"
#endif

#include <QToolButton>

#include <optional>
#include <string>

namespace destiny::ui {

class AppSession;

/// Clip-relative frame shown at the playhead, kept inside the clip so that
/// editing with the playhead outside the clip edits its first/last frame.
[[nodiscard]] std::int64_t clipLocalFrame(const model::Clip& clip, std::int64_t playhead);

/// The diamond next to an animatable value (AE/AviUtl-style "stopwatch").
///
///   hollow grey   : no keyframes (click: start animating, keyframe here)
///   hollow accent : animated, no keyframe at the playhead (click: add one)
///   filled accent : keyframe at the playhead (click: remove it)
///
/// Right click: interpolation of the keyframe at the playhead, jump to the
/// previous/next keyframe, remove the animation. Every action is one undo step.
class KeyframeButton final : public QToolButton {
    Q_OBJECT

public:
    enum class State { Off, Animated, OnKey };

    explicit KeyframeButton(AppSession& session, QWidget* parent = nullptr);

    /// Empty path or no clip: the button is disabled.
    void setTarget(std::optional<model::ClipId> clip, std::string path);
    [[nodiscard]] State state() const noexcept { return m_state; }
    [[nodiscard]] bool hasExpression() const;
    [[nodiscard]] const std::string& path() const noexcept { return m_path; }
    [[nodiscard]] const std::optional<model::ClipId>& clipId() const noexcept { return m_clip; }

    /// Performs the click action (also used by tests).
    void toggle();
    /// Builds the right-click menu (also used by tests).
    void populateMenu(class QMenu& menu);

signals:
    /// setTarget changed the clip or the value.
    void targetChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void refresh();
    [[nodiscard]] const model::Clip* clip() const;

    AppSession& m_session;
    std::optional<model::ClipId> m_clip;
    std::string m_path;
    State m_state = State::Off;
};

} // namespace destiny::ui
