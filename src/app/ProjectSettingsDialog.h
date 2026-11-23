#pragma once

#include <QDialog>

class QComboBox;
class QLabel;
class QSpinBox;

namespace destiny::ui {

class AppSession;

/// Resolution, frame rate and sample rate of the project.
class ProjectSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    ProjectSettingsDialog(AppSession& session, QWidget* parent = nullptr);

    void accept() override;

private:
    AppSession& m_session;
    QComboBox* m_resolution = nullptr;
    QSpinBox* m_width = nullptr;
    QSpinBox* m_height = nullptr;
    QComboBox* m_fps = nullptr;
    QComboBox* m_sampleRate = nullptr;
    QLabel* m_note = nullptr;
};

} // namespace destiny::ui
