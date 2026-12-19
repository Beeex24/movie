#pragma once

#include <QWidget>

class QComboBox;
class QLabel;

namespace destiny::ui {

class ActionManager;
class AppSession;
class PreviewInteraction;
class PreviewPresenter;
class PreviewView;

/// Preview dock: rendered frame of the playhead position + transport bar
/// (timecode, frame step, play/pause, stop, preview resolution).
class PreviewPanel final : public QWidget {
    Q_OBJECT

public:
    PreviewPanel(ActionManager& actions, AppSession& session, QWidget* parent = nullptr);
    ~PreviewPanel() override;

    [[nodiscard]] PreviewPresenter& presenter() noexcept { return *m_presenter; }
    [[nodiscard]] PreviewView& view() noexcept { return *m_view; }
    [[nodiscard]] PreviewInteraction& interaction() noexcept { return *m_interaction; }

private:
    PreviewPresenter* m_presenter = nullptr;
    PreviewView* m_view = nullptr;
    PreviewInteraction* m_interaction = nullptr;
    QLabel* m_stats = nullptr;
    QComboBox* m_quality = nullptr;
};

} // namespace destiny::ui
