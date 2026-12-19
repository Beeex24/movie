#include "Icons.h"

#include "Theme.h"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace destiny::ui {

namespace {

constexpr qreal kGrid = 24.0;
constexpr qreal kStroke = 1.75;

void strokePath(QPainter& p, const QPainterPath& path, const QColor& color)
{
    QPen pen(color, kStroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void fillPath(QPainter& p, const QPainterPath& path, const QColor& color)
{
    p.setPen(QPen(color, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(color);
    p.drawPath(path);
}

QPainterPath poly(std::initializer_list<QPointF> pts, bool closed)
{
    QPainterPath path;
    auto it = pts.begin();
    path.moveTo(*it);
    for (++it; it != pts.end(); ++it) {
        path.lineTo(*it);
    }
    if (closed) {
        path.closeSubpath();
    }
    return path;
}

QPainterPath line(qreal x1, qreal y1, qreal x2, qreal y2)
{
    return poly({{x1, y1}, {x2, y2}}, false);
}

QPainterPath roundRect(qreal x, qreal y, qreal w, qreal h, qreal r)
{
    QPainterPath path;
    path.addRoundedRect(QRectF(x, y, w, h), r, r);
    return path;
}

QPainterPath undoArrow(bool mirrored)
{
    QPainterPath path;
    path.moveTo(9, 6);
    path.lineTo(5, 10);
    path.lineTo(9, 14);
    path.moveTo(5, 10);
    path.lineTo(14.5, 10);
    path.arcTo(QRectF(10.5, 10, 9, 9), 90, -180); // right half-circle down
    path.lineTo(10, 19);
    if (!mirrored) {
        return path;
    }
    QTransform t;
    t.translate(kGrid, 0);
    t.scale(-1, 1);
    return t.map(path);
}

void drawGlyph(QPainter& p, IconId id, const QColor& c)
{
    switch (id) {
    case IconId::New:
        strokePath(p, poly({{6, 3}, {14, 3}, {18, 7}, {18, 21}, {6, 21}}, true), c);
        strokePath(p, poly({{14, 3}, {14, 7}, {18, 7}}, false), c);
        strokePath(p, line(12, 11, 12, 17), c);
        strokePath(p, line(9, 14, 15, 14), c);
        break;
    case IconId::Open:
        strokePath(p, poly({{3, 6}, {9, 6}, {11, 8}, {21, 8}, {21, 18}, {3, 18}}, true), c);
        strokePath(p, line(3, 11, 21, 11), c);
        break;
    case IconId::Save:
        strokePath(p, roundRect(4, 4, 16, 16, 2), c);
        strokePath(p, poly({{8, 4}, {8, 9}, {15, 9}, {15, 4}}, false), c);
        strokePath(p, roundRect(8, 14, 8, 6, 1), c);
        break;
    case IconId::Import:
        strokePath(p, line(12, 3, 12, 14), c);
        strokePath(p, poly({{8, 10}, {12, 14}, {16, 10}}, false), c);
        strokePath(p, poly({{4, 15}, {4, 20}, {20, 20}, {20, 15}}, false), c);
        break;
    case IconId::Export:
        strokePath(p, line(12, 14, 12, 3), c);
        strokePath(p, poly({{8, 7}, {12, 3}, {16, 7}}, false), c);
        strokePath(p, poly({{4, 15}, {4, 20}, {20, 20}, {20, 15}}, false), c);
        break;
    case IconId::Undo: strokePath(p, undoArrow(false), c); break;
    case IconId::Redo: strokePath(p, undoArrow(true), c); break;
    case IconId::Split:
        strokePath(p, line(12, 3, 12, 21), c);
        strokePath(p, poly({{4, 8}, {9, 8}, {9, 16}, {4, 16}}, false), c);
        strokePath(p, poly({{20, 8}, {15, 8}, {15, 16}, {20, 16}}, false), c);
        break;
    case IconId::Snap: {
        QPainterPath path;
        path.moveTo(6, 4);
        path.lineTo(6, 12);
        path.arcTo(QRectF(6, 6, 12, 12), 180, 180);
        path.lineTo(18, 4);
        path.lineTo(14, 4);
        path.lineTo(14, 12);
        path.arcTo(QRectF(10, 10, 4, 4), 0, -180);
        path.lineTo(10, 4);
        path.closeSubpath();
        strokePath(p, path, c);
        strokePath(p, line(6, 8, 10, 8), c);
        strokePath(p, line(14, 8, 18, 8), c);
        break;
    }
    case IconId::ZoomIn:
    case IconId::ZoomOut: {
        QPainterPath circle;
        circle.addEllipse(QPointF(10.5, 10.5), 6, 6);
        strokePath(p, circle, c);
        strokePath(p, line(15, 15, 20, 20), c);
        strokePath(p, line(8, 10.5, 13, 10.5), c);
        if (id == IconId::ZoomIn) {
            strokePath(p, line(10.5, 8, 10.5, 13), c);
        }
        break;
    }
    case IconId::Play: fillPath(p, poly({{8, 5}, {19, 12}, {8, 19}}, true), c); break;
    case IconId::Pause:
        fillPath(p, roundRect(7, 5, 3.5, 14, 1), c);
        fillPath(p, roundRect(13.5, 5, 3.5, 14, 1), c);
        break;
    case IconId::Stop: fillPath(p, roundRect(6.5, 6.5, 11, 11, 1.5), c); break;
    case IconId::StepBack:
        fillPath(p, roundRect(5, 6, 2.5, 12, 1), c);
        fillPath(p, poly({{18, 6}, {9.5, 12}, {18, 18}}, true), c);
        break;
    case IconId::StepForward:
        fillPath(p, roundRect(16.5, 6, 2.5, 12, 1), c);
        fillPath(p, poly({{6, 6}, {14.5, 12}, {6, 18}}, true), c);
        break;
    case IconId::Media:
        strokePath(p, roundRect(4, 5, 16, 14, 2), c);
        strokePath(p, line(8, 5, 8, 19), c);
        strokePath(p, line(16, 5, 16, 19), c);
        strokePath(p, line(4, 12, 8, 12), c);
        strokePath(p, line(16, 12, 20, 12), c);
        break;
    case IconId::Preview:
        strokePath(p, roundRect(3, 5, 18, 12, 2), c);
        strokePath(p, line(12, 17, 12, 20), c);
        strokePath(p, line(8.5, 20, 15.5, 20), c);
        break;
    case IconId::Timeline:
        strokePath(p, roundRect(4, 5, 9, 3.5, 1), c);
        strokePath(p, roundRect(8, 10.25, 12, 3.5, 1), c);
        strokePath(p, roundRect(4, 15.5, 7, 3.5, 1), c);
        break;
    case IconId::Properties:
        strokePath(p, line(4, 7, 20, 7), c);
        strokePath(p, line(4, 12, 20, 12), c);
        strokePath(p, line(4, 17, 20, 17), c);
        for (const QPointF knob : {QPointF(9, 7), QPointF(15, 12), QPointF(11, 17)}) {
            QPainterPath dot;
            dot.addEllipse(knob, 2.2, 2.2);
            fillPath(p, dot, c);
        }
        break;
    case IconId::Effects:
        strokePath(p, poly({{11, 3}, {13, 9}, {19, 11}, {13, 13}, {11, 19}, {9, 13}, {3, 11}, {9, 9}}, true), c);
        strokePath(p, line(18.5, 16, 18.5, 21), c);
        strokePath(p, line(16, 18.5, 21, 18.5), c);
        break;
    case IconId::Close:
        strokePath(p, line(7, 7, 17, 17), c);
        strokePath(p, line(17, 7, 7, 17), c);
        break;
    case IconId::Float:
        strokePath(p, roundRect(9, 4, 11, 11, 1.5), c);
        strokePath(p, poly({{15, 15}, {15, 20}, {4, 20}, {4, 9}, {9, 9}}, false), c);
        break;
    case IconId::Info: {
        QPainterPath circle;
        circle.addEllipse(QPointF(12, 12), 9, 9);
        strokePath(p, circle, c);
        strokePath(p, line(12, 11, 12, 16.5), c);
        QPainterPath dot;
        dot.addEllipse(QPointF(12, 7.75), 1.1, 1.1);
        fillPath(p, dot, c);
        break;
    }
    case IconId::Audio:
        // waveform bars
        strokePath(p, line(4, 10, 4, 14), c);
        strokePath(p, line(8, 7, 8, 17), c);
        strokePath(p, line(12, 4, 12, 20), c);
        strokePath(p, line(16, 8, 16, 16), c);
        strokePath(p, line(20, 10.5, 20, 13.5), c);
        break;
    case IconId::Camera: {
        strokePath(p, roundRect(3, 7, 13, 11, 2), c);
        strokePath(p, poly({{16, 10.5}, {21, 7.5}, {21, 17.5}, {16, 14.5}}, true), c);
        break;
    }
    case IconId::Image: {
        strokePath(p, roundRect(3.5, 5, 17, 14, 2), c);
        strokePath(p, poly({{3.5, 16}, {9, 11}, {13, 15}, {15.5, 12.5}, {20.5, 17}}, false), c);
        QPainterPath sun;
        sun.addEllipse(QPointF(15.5, 9), 1.6, 1.6);
        strokePath(p, sun, c);
        break;
    }
    case IconId::Warning:
        strokePath(p, poly({{12, 3.5}, {21, 19.5}, {3, 19.5}}, true), c);
        strokePath(p, line(12, 9.5, 12, 14), c);
        {
            QPainterPath dot;
            dot.addEllipse(QPointF(12, 16.8), 1.1, 1.1);
            fillPath(p, dot, c);
        }
        break;
    case IconId::Lock:
    case IconId::Unlock: {
        strokePath(p, roundRect(5.5, 10.5, 13, 10, 2), c);
        QPainterPath shackle;
        shackle.moveTo(8.5, 10.5);
        shackle.lineTo(8.5, 7.5);
        shackle.arcTo(QRectF(8.5, 4, 7, 7), 180, -180);
        if (id == IconId::Lock) {
            shackle.lineTo(15.5, 10.5);
        }
        strokePath(p, shackle, c);
        break;
    }
    case IconId::Eye:
    case IconId::EyeOff: {
        QPainterPath eye;
        eye.moveTo(2.5, 12);
        eye.quadTo(12, 3, 21.5, 12);
        eye.quadTo(12, 21, 2.5, 12);
        strokePath(p, eye, c);
        QPainterPath pupil;
        pupil.addEllipse(QPointF(12, 12), 3, 3);
        strokePath(p, pupil, c);
        if (id == IconId::EyeOff) {
            strokePath(p, line(4, 20, 20, 4), c);
        }
        break;
    }
    case IconId::Speaker:
    case IconId::SpeakerOff:
        strokePath(p, poly({{4, 9.5}, {7.5, 9.5}, {12, 5.5}, {12, 18.5}, {7.5, 14.5}, {4, 14.5}}, true), c);
        if (id == IconId::Speaker) {
            QPainterPath wave;
            wave.arcMoveTo(QRectF(10, 8, 8, 8), 45);
            wave.arcTo(QRectF(10, 8, 8, 8), 45, -90);
            strokePath(p, wave, c);
            QPainterPath wave2;
            wave2.arcMoveTo(QRectF(8, 5, 13, 14), 45);
            wave2.arcTo(QRectF(8, 5, 13, 14), 45, -90);
            strokePath(p, wave2, c);
        } else {
            strokePath(p, line(15, 9.5, 20, 14.5), c);
            strokePath(p, line(20, 9.5, 15, 14.5), c);
        }
        break;
    case IconId::Text:
        strokePath(p, poly({{5, 7}, {5, 5}, {19, 5}, {19, 7}}, false), c);
        strokePath(p, line(12, 5, 12, 19), c);
        strokePath(p, line(9.5, 19, 14.5, 19), c);
        break;
    case IconId::Plus:
        strokePath(p, line(12, 5, 12, 19), c);
        strokePath(p, line(5, 12, 19, 12), c);
        break;
    case IconId::ArrowUp:
        strokePath(p, line(12, 19, 12, 5), c);
        strokePath(p, poly({{6, 11}, {12, 5}, {18, 11}}, false), c);
        break;
    case IconId::ArrowDown:
        strokePath(p, line(12, 5, 12, 19), c);
        strokePath(p, poly({{6, 13}, {12, 19}, {18, 13}}, false), c);
        break;
    case IconId::Trash:
        strokePath(p, line(4.5, 7, 19.5, 7), c);
        strokePath(p, poly({{9.5, 7}, {9.5, 4.5}, {14.5, 4.5}, {14.5, 7}}, false), c);
        strokePath(p, poly({{6.5, 7}, {7.5, 20}, {16.5, 20}, {17.5, 7}}, false), c);
        strokePath(p, line(10.5, 10.5, 10.5, 16.5), c);
        strokePath(p, line(13.5, 10.5, 13.5, 16.5), c);
        break;
    case IconId::Duplicate:
        strokePath(p, roundRect(8.5, 8.5, 11, 11, 2), c);
        strokePath(p, poly({{15.5, 8.5}, {15.5, 4.5}, {4.5, 4.5}, {4.5, 15.5}, {8.5, 15.5}}, false), c);
        break;
    case IconId::Reset: {
        QPainterPath arc;
        arc.arcMoveTo(QRectF(5, 5, 14, 14), 120);
        arc.arcTo(QRectF(5, 5, 14, 14), 120, -300);
        strokePath(p, arc, c);
        strokePath(p, poly({{4.5, 4.5}, {8.5, 6.5}, {6, 10}}, false), c);
        break;
    }
    case IconId::More:
    case IconId::Grip: {
        QPainterPath dots;
        const bool grip = id == IconId::Grip;
        for (int i = 0; i < 3; ++i) {
            const qreal y = 6 + 6 * i;
            if (grip) {
                dots.addEllipse(QPointF(9, y), 1.4, 1.4);
                dots.addEllipse(QPointF(15, y), 1.4, 1.4);
            } else {
                dots.addEllipse(QPointF(12, y), 1.6, 1.6);
            }
        }
        fillPath(p, dots, c);
        break;
    }
    case IconId::ChevronRight: strokePath(p, poly({{9.5, 6}, {15.5, 12}, {9.5, 18}}, false), c); break;
    case IconId::ChevronDown: strokePath(p, poly({{6, 9.5}, {12, 15.5}, {18, 9.5}}, false), c); break;
    case IconId::Search: {
        QPainterPath lens;
        lens.addEllipse(QPointF(10.5, 10.5), 5.5, 5.5);
        strokePath(p, lens, c);
        strokePath(p, line(14.5, 14.5, 19.5, 19.5), c);
        break;
    }
    case IconId::Count_: break;
    }
}

class LineIconEngine final : public QIconEngine {
public:
    explicit LineIconEngine(IconId id) : m_id(id) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        paintIcon(*painter, m_id, rect, colorFor(mode, state));
    }

    // `size` is in device pixels; QIcon applies the device pixel ratio itself
    // (the default scaledPixmap() forwards here), so this works at any DPI.
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paintIcon(p, m_id, QRectF(QPointF(0, 0), QSizeF(size)), colorFor(mode, state));
        return pm;
    }

    QIconEngine* clone() const override { return new LineIconEngine(m_id); }

private:
    static QColor colorFor(QIcon::Mode mode, QIcon::State state)
    {
        const auto& c = darkColors();
        if (mode == QIcon::Disabled) {
            return c.textDisabled;
        }
        if (state == QIcon::On || mode == QIcon::Selected) {
            return c.accent;
        }
        return c.text;
    }

    IconId m_id;
};

} // namespace

void paintIcon(QPainter& painter, IconId id, const QRectF& target, const QColor& color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(target.topLeft());
    painter.scale(target.width() / kGrid, target.height() / kGrid);
    drawGlyph(painter, id, color);
    painter.restore();
}

QIcon makeIcon(IconId id)
{
    return QIcon(new LineIconEngine(id));
}

} // namespace destiny::ui
