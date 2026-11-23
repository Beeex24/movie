#pragma once

#include "Exporter.h"

#include <QDialog>

#include <vector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStackedWidget;

namespace destiny::ui {

class AppSession;

/// "動画を書き出し": settings, then progress (cancellable), then the result.
/// The dialog stays modal while exporting so the user sees the progress and
/// can cancel; the export itself runs on the Exporter's thread.
///
/// Controls are named "export.<name>" (tests).
class ExportDialog final : public QDialog {
    Q_OBJECT

public:
    ExportDialog(AppSession& session, QWidget* parent = nullptr);

    [[nodiscard]] ExportOptions options() const;
    /// Starts the export with the current settings (the 書き出し button).
    void startExport();
    [[nodiscard]] Exporter& exporter() noexcept { return m_exporter; }
    [[nodiscard]] const QString& resultMessage() const noexcept { return m_result; }
    [[nodiscard]] bool succeeded() const noexcept { return m_ok; }

    /// Presets of the spec: 1920x1080/60, 1920x1080/30, 1280x720/30. A preset
    /// is offered only when its aspect ratio matches the project.
    struct Preset {
        QString name;
        int width;
        int height;
        FrameRate rate;
    };
    [[nodiscard]] static std::vector<Preset> presets();
    /// Selects a preset by index into presets() (tests). Returns false when not offered.
    bool selectPreset(int index);

    /// Default bitrate for a size and frame rate (about 12 Mbps for 1080p30).
    [[nodiscard]] static int suggestedVideoKbps(int width, int height, double fps);

protected:
    void reject() override; ///< Esc / close while exporting = cancel first

private:
    void buildSettingsPage();
    void buildProgressPage();
    QWidget* buildNvencBox(QWidget* parent);
    [[nodiscard]] media::NvencSettings nvencSettings() const;
    void updateSummary();
    [[nodiscard]] std::pair<int, int> outputSize() const;
    [[nodiscard]] FrameRate outputRate() const;
    void applyPreset(int index);
    void onProgress(qint64 done, qint64 total, double fps);
    void onFinished(bool ok, bool cancelled, const QString& message, const QString& encoder);

    AppSession& m_session;
    Exporter m_exporter;
    QStackedWidget* m_pages = nullptr;

    QLineEdit* m_path = nullptr;
    QComboBox* m_preset = nullptr;
    QComboBox* m_size = nullptr;
    QComboBox* m_fps = nullptr;
    QLabel* m_fpsNote = nullptr;
    QComboBox* m_quality = nullptr;
    QSpinBox* m_videoKbps = nullptr;
    QCheckBox* m_audio = nullptr;
    QComboBox* m_audioKbps = nullptr;
    QComboBox* m_encoder = nullptr;
    QWidget* m_nvencBox = nullptr;
    QComboBox* m_nvPreset = nullptr;
    QComboBox* m_nvRate = nullptr;
    QSpinBox* m_nvQuality = nullptr;
    QSpinBox* m_nvBFrames = nullptr;
    QComboBox* m_nvMultipass = nullptr;
    QCheckBox* m_nvAq = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_licenseNote = nullptr;
    QPushButton* m_start = nullptr;

    QLabel* m_progressLabel = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_cancel = nullptr;
    QLabel* m_resultLabel = nullptr;
    QPushButton* m_openFolder = nullptr;
    QPushButton* m_close = nullptr;

    bool m_applyingPreset = false;
    QString m_result;
    bool m_ok = false;
};

} // namespace destiny::ui
