#pragma once

#include <QWidget>

class QScrollBar;

namespace destiny::ui {

class ActionManager;
class AppSession;
class TimelineCanvas;

/// Timeline dock content: tool strip + canvas + scroll bars.
class TimelinePanel final : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(ActionManager& actions, AppSession& session, QWidget* parent = nullptr);

    [[nodiscard]] TimelineCanvas* canvas() const noexcept { return m_canvas; }

private:
    void syncScrollBars();

    TimelineCanvas* m_canvas = nullptr;
    QScrollBar* m_hbar = nullptr;
    QScrollBar* m_vbar = nullptr;
    bool m_syncing = false;
};

} // namespace destiny::ui
