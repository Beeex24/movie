#pragma once

#include <QWidget>

#include <utility>
#include <vector>

namespace destiny::ui {

/// Tone curve editor (トーンカーブ): a 0..255 square with the curve through
/// its points. Click on empty space adds a point, drag moves one, right
/// click (or double click) removes one (the two ends stay). The curve is
/// drawn like the effect computes it (model::curveTable).
class CurveWidget final : public QWidget {
    Q_OBJECT

public:
    explicit CurveWidget(QWidget* parent = nullptr);

    void setPoints(std::vector<std::pair<double, double>> points);
    [[nodiscard]] const std::vector<std::pair<double, double>>& points() const { return m_points; }
    /// Line colour (white for RGB, red / green / blue for the channels).
    void setCurveColor(const QColor& c);

    /// Widget position of a curve point (tests).
    [[nodiscard]] QPointF toWidget(double x, double y) const;

    [[nodiscard]] QSize sizeHint() const override { return {220, 220}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int w) const override { return w; }

signals:
    /// The user finished a change (release of a drag, an added / removed point).
    void edited(const std::vector<std::pair<double, double>>& points);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] QRectF plot() const;
    [[nodiscard]] std::pair<double, double> toCurve(const QPointF& p) const;
    [[nodiscard]] int pointAt(const QPointF& p) const;
    void remove(int index);

    std::vector<std::pair<double, double>> m_points{{0, 0}, {255, 255}};
    QColor m_color{0xE8, 0xE8, 0xE8};
    int m_drag = -1;
    bool m_moved = false;
};

} // namespace destiny::ui
