#include "tracking/TrackView.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace destiny::ui {

TrackView::TrackView(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("tracking.view"));
    setMinimumSize(480, 270);
    setCursor(Qt::CrossCursor);
}

void TrackView::setFrame(const QImage& frame)
{
    m_frame = frame;
    update();
}

void TrackView::setPoints(const std::map<std::int64_t, model::TrackPoint>& points, std::int64_t current)
{
    m_points = points;
    m_current = current;
    update();
}

void TrackView::setPoint(std::optional<QPointF> point)
{
    m_point = point;
    update();
}

void TrackView::setSizes(int pattern, int search)
{
    m_pattern = pattern;
    m_search = search;
    update();
}

QRectF TrackView::imageRect() const
{
    if (m_frame.isNull()) {
        return QRectF(rect());
    }
    const QSizeF s = QSizeF(m_frame.size()).scaled(QSizeF(size()), Qt::KeepAspectRatio);
    return QRectF(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s);
}

QPointF TrackView::toVideo(const QPointF& widgetPos) const
{
    const QRectF r = imageRect();
    if (m_frame.isNull() || r.width() <= 0) {
        return {};
    }
    const double k = m_frame.width() / r.width();
    return (widgetPos - r.topLeft()) * k;
}

QPointF TrackView::toWidget(const QPointF& videoPos) const
{
    const QRectF r = imageRect();
    if (m_frame.isNull() || m_frame.width() <= 0) {
        return {};
    }
    return r.topLeft() + videoPos * (r.width() / m_frame.width());
}

void TrackView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(16, 16, 20));
    if (m_frame.isNull()) {
        p.setPen(QColor(200, 200, 200));
        p.drawText(rect(), Qt::AlignCenter, tr("フレームを読み込めません"));
        return;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(imageRect(), m_frame);
    p.setRenderHint(QPainter::Antialiasing);
    const double k = imageRect().width() / m_frame.width();
    // The tracked path; low-confidence points in orange.
    if (m_points.size() >= 2) {
        QPainterPath path;
        bool started = false;
        for (const auto& [f, pt] : m_points) {
            const QPointF w = toWidget(QPointF(pt.x, pt.y));
            if (!started) {
                path.moveTo(w);
                started = true;
            } else {
                path.lineTo(w);
            }
        }
        p.setPen(QPen(QColor(0, 0, 0, 150), 3));
        p.drawPath(path);
        p.setPen(QPen(QColor(0x4E, 0xC9, 0xB0), 1.4));
        p.drawPath(path);
    }
    for (const auto& [f, pt] : m_points) {
        p.setPen(Qt::NoPen);
        p.setBrush(pt.confidence < 0.8 ? QColor(0xF2, 0x9A, 0x4E) : QColor(0x4E, 0xC9, 0xB0));
        p.drawEllipse(toWidget(QPointF(pt.x, pt.y)), f == m_current ? 3.5 : 1.8, f == m_current ? 3.5 : 1.8);
    }
    if (m_point) {
        const QPointF c = toWidget(*m_point);
        const double half = m_pattern * k / 2, outer = m_search * k / 2;
        for (const auto& [color, width] : {std::pair{QColor(0, 0, 0, 160), 3.0}, std::pair{QColor(0xF2, 0xC1, 0x4E), 1.4}}) {
            p.setPen(QPen(color, width));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(c - QPointF(half, half), QSizeF(2 * half, 2 * half)));
            p.setPen(QPen(color, width, Qt::DashLine));
            p.drawRect(QRectF(c - QPointF(outer, outer), QSizeF(2 * outer, 2 * outer)));
            p.setPen(QPen(color, width));
            p.drawLine(c - QPointF(6, 0), c + QPointF(6, 0));
            p.drawLine(c - QPointF(0, 6), c + QPointF(0, 6));
        }
    }
}

void TrackView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && !m_frame.isNull()) {
        emit pointPlaced(toVideo(event->position()));
    }
}

void TrackView::mouseMoveEvent(QMouseEvent* event)
{
    if ((event->buttons() & Qt::LeftButton) && !m_frame.isNull()) {
        emit pointPlaced(toVideo(event->position()));
    }
}

} // namespace destiny::ui
