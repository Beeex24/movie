#pragma once

#include "preview/PreviewRenderer.h"

#include <QImage>
#include <QObject>
#include <QSize>

#include <memory>
#include <optional>
#include <vector>

namespace destiny::ui {

class AppSession;
class PreviewRenderer;

/// Keeps the preview in sync with the document: whenever the playhead, the
/// timeline, the settings or an asset changes it builds a FramePlan (UI
/// thread, cheap) and hands it to the PreviewRenderer. Identical consecutive
/// plans are not rendered again.
class PreviewPresenter final : public QObject {
    Q_OBJECT

public:
    explicit PreviewPresenter(AppSession& session, QObject* parent = nullptr);
    ~PreviewPresenter() override;

    /// 1 = full resolution, 2 = half, 4 = quarter.
    void setScaleDivisor(int divisor);
    [[nodiscard]] int scaleDivisor() const noexcept { return m_divisor; }
    [[nodiscard]] QSize canvasSize() const;

    [[nodiscard]] const QImage& currentImage() const noexcept { return m_image; }
    [[nodiscard]] qint64 currentFrame() const noexcept { return m_imageFrame; }
    /// Object boxes of the shown frame (canvas pixels), back to front.
    [[nodiscard]] const LayerBoxes& currentBoxes() const noexcept { return m_boxes; }
    /// Canvas pixels per project pixel.
    [[nodiscard]] double canvasScale() const;

    /// Requests a render of the current state (coalesced).
    void refresh();
    /// The plan most recently sent to the renderer (tests: draft flags etc.).
    [[nodiscard]] const std::optional<render::FramePlan>& lastRequestedPlan() const noexcept { return m_lastPlan; }

signals:
    void frameShown(const QImage& image, qint64 frame);
    void renderTimeChanged(double milliseconds);

private:
    void sendRequest();
    void onFrameRendered(const QImage& image, qint64 frame, quint64 serial, double ms, const LayerBoxes& boxes);

    AppSession& m_session;
    std::unique_ptr<PreviewRenderer> m_renderer;
    int m_divisor = 2;
    bool m_scheduled = false;
    quint64 m_serial = 0;
    quint64 m_shownSerial = 0;
    std::optional<render::FramePlan> m_lastPlan;
    std::size_t m_lastPathsHash = 0;
    QImage m_image;
    LayerBoxes m_boxes;
    qint64 m_imageFrame = -1;
};

} // namespace destiny::ui
