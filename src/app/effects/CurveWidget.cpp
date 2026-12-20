#include "CurveWidget.h"

#include "destiny/model/Effect.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

CurveWidget::CurveWidget(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(140, 140);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setMouseTracking(false);
    setToolTip(tr("クリックで点を追加、ドラッグで移動、右クリックかダブルクリックで削除"));
}

void CurveWidget::setPoints(std::vector<std::pair<double, double>> points)
{
    if (m_drag >= 0) {
        return; // never while dragging
    }
    m_points = std::move(points);
    update();
}

void CurveWidget::setCurveColor(const QColor& c)
{
    m_color = c;
    update();
}

QRectF CurveWidget::plot() const
{
    const double side = std::min(width(), height()) - 12.0;
    return {(width() - side) / 2.0, (height() - side) / 2.0, side, side};
}

QPointF CurveWidget::toWidget(double x, double y) const
{
    const QRectF r = plot();
    return {r.left() + x / 255.0 * r.width(), r.bottom() - y / 255.0 * r.height()};
}

std::pair<double, double> CurveWidget::toCurve(const QPointF& p) const
{
    const QRectF r = plot();
    return {std::clamp((p.x() - r.left()) / r.width() * 255.0, 0.0, 255.0),
            std::clamp((r.bottom() - p.y()) / r.height() * 255.0, 0.0, 255.0)};
}

int CurveWidget::pointAt(const QPointF& p) const
{
    int best = -1;
    double bestD = 9.0;
    for (std::size_t i = 0; i < m_points.size(); ++i) {
        const QPointF w = toWidget(m_points[i].first, m_points[i].second);
        const double d = std::hypot(w.x() - p.x(), w.y() - p.y());
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void CurveWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = plot();
    p.fillRect(r, QColor(0x1B, 0x1C, 0x20));
    p.setPen(QPen(QColor(0x3A, 0x3C, 0x42), 1));
    for (int i = 1; i < 4; ++i) {
        const double t = i / 4.0;
        p.drawLine(QPointF(r.left() + t * r.width(), r.top()), QPointF(r.left() + t * r.width(), r.bottom()));
        p.drawLine(QPointF(r.left(), r.top() + t * r.height()), QPointF(r.right(), r.top() + t * r.height()));
    }
    p.setPen(QPen(QColor(0x50, 0x52, 0x58), 1, Qt::DashLine));
    p.drawLine(r.bottomLeft(), r.topRight());
    p.setPen(QPen(QColor(0x50, 0x52, 0x58), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);
    const auto table = model::curveTable(m_points);
    QPainterPath path;
    for (int i = 0; i < 256; ++i) {
        const QPointF w = toWidget(i, table[static_cast<std::size_t>(i)]);
        if (i == 0) {
            path.moveTo(w);
        } else {
            path.lineTo(w);
        }
    }
    p.setPen(QPen(m_color, 2));
    p.drawPath(path);
    for (std::size_t i = 0; i < m_points.size(); ++i) {
        const QPointF w = toWidget(m_points[i].first, m_points[i].second);
        p.setPen(QPen(QColor(0, 0, 0, 180), 1));
        p.setBrush(static_cast<int>(i) == m_drag ? QColor(0xFF, 0xC8, 0x50) : m_color);
        p.drawRect(QRectF(w.x() - 4, w.y() - 4, 8, 8));
    }
}

void CurveWidget::remove(int index)
{
    if (index <= 0 || index >= static_cast<int>(m_points.size()) - 1) {
        return; // the ends stay
    }
    m_points.erase(m_points.begin() + index);
    update();
    emit edited(m_points);
}

void CurveWidget::mousePressEvent(QMouseEvent* event)
{
    if (!isEnabled()) {
        return;
    }
    const int hit = pointAt(event->position());
    if (event->button() == Qt::RightButton) {
        remove(hit);
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    m_moved = false;
    if (hit >= 0) {
        m_drag = hit;
    } else {
        const auto c = toCurve(event->position());
        auto it = std::lower_bound(m_points.begin(), m_points.end(), c);
        it = m_points.insert(it, c);
        m_drag = static_cast<int>(it - m_points.begin());
        m_moved = true; // a new point is a change even without moving
    }
    update();
}

void CurveWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (m_drag < 0) {
        return;
    }
    auto c = toCurve(event->position());
    const auto n = static_cast<int>(m_points.size());
    // Between the neighbours; the ends keep their x.
    const double lo = m_drag > 0 ? m_points[static_cast<std::size_t>(m_drag - 1)].first + 1 : 0.0;
    const double hi = m_drag < n - 1 ? m_points[static_cast<std::size_t>(m_drag + 1)].first - 1 : 255.0;
    if (m_drag == 0) {
        c.first = std::min(c.first, hi);
    } else if (m_drag == n - 1) {
        c.first = std::max(c.first, lo);
    } else {
        c.first = std::clamp(c.first, lo, hi);
    }
    m_points[static_cast<std::size_t>(m_drag)] = {std::round(c.first), std::round(c.second)};
    m_moved = true;
    update();
}

void CurveWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || m_drag < 0) {
        return;
    }
    m_drag = -1;
    update();
    if (m_moved) {
        emit edited(m_points);
    }
}

void CurveWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    remove(pointAt(event->position()));
}

} // namespace destiny::ui
