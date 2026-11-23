#include "PropertyWidgets.h"

#include <QColorDialog>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>

#include <cmath>

namespace destiny::ui {

ColorButton::ColorButton(QWidget* parent) : QToolButton(parent)
{
    setIconSize(QSize(36, 16));
    setToolTip(tr("クリックして色を選択"));
    updateIcon();
    connect(this, &QToolButton::clicked, this, [this] {
        const QColor picked = QColorDialog::getColor(QColor::fromRgba(m_color), this, tr("色の選択"),
                                                     QColorDialog::ShowAlphaChannel);
        if (picked.isValid() && picked.rgba() != m_color) {
            setColor(picked.rgba());
            emit colorChanged(m_color);
        }
    });
}

void ColorButton::setColor(quint32 argb)
{
    m_color = argb;
    updateIcon();
}

void ColorButton::updateIcon()
{
    QPixmap pm(iconSize() * 2);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    const QRectF r(0.5, 0.5, iconSize().width() - 1, iconSize().height() - 1);
    // Checkerboard so that transparency is visible.
    for (int y = 0; y < iconSize().height(); y += 4) {
        for (int x = 0; x < iconSize().width(); x += 4) {
            p.fillRect(QRect(x, y, 4, 4), ((x + y) / 4) % 2 ? QColor(120, 120, 120) : QColor(80, 80, 80));
        }
    }
    p.fillRect(r, QColor::fromRgba(m_color));
    p.setPen(QColor(0, 0, 0, 160));
    p.drawRect(r);
    p.end();
    setIcon(QIcon(pm));
}

QDoubleSpinBox* makeSpin(QWidget* parent, double min, double max, int decimals, double step, const QString& suffix)
{
    auto* box = new QDoubleSpinBox(parent);
    box->setRange(min, max);
    box->setDecimals(decimals);
    box->setSingleStep(step);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false);
    box->setAccelerated(true);
    box->setMinimumWidth(80);
    box->setAlignment(Qt::AlignRight);
    return box;
}

void setQuietly(QDoubleSpinBox* box, double value)
{
    if (std::abs(box->value() - value) < std::pow(10.0, -box->decimals()) / 2.0) {
        return;
    }
    const QSignalBlocker block(box);
    box->setValue(value);
}

} // namespace destiny::ui
