#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QImage>
#include <QWidget>

#include <map>
#include <optional>

namespace destiny::ui {

/// The video frame of the tracking window with the tracked path, the point
/// at this frame and its pattern / search squares. Click or drag to place
/// the point (video pixels).
class TrackView final : public QWidget {
    Q_OBJECT

public:
    explicit TrackView(QWidget* parent = nullptr);

    void setFrame(const QImage& frame); ///< video pixels = image pixels
    void setPoints(const std::map<std::int64_t, model::TrackPoint>& points, std::int64_t current);
    void setPoint(std::optional<QPointF> point); ///< the point at this frame (video pixels)
    void setSizes(int pattern, int search);
    [[nodiscard]] QPointF toVideo(const QPointF& widgetPos) const;
    [[nodiscard]] QPointF toWidget(const QPointF& videoPos) const;

signals:
    void pointPlaced(QPointF videoPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] QRectF imageRect() const;

    QImage m_frame;
    std::map<std::int64_t, model::TrackPoint> m_points;
    std::int64_t m_current = 0;
    std::optional<QPointF> m_point;
    int m_pattern = 40;
    int m_search = 120;
};

} // namespace destiny::ui
