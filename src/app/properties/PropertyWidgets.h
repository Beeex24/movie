#pragma once

#include <QDoubleSpinBox>
#include <QToolButton>

namespace destiny::ui {

/// Colour swatch that opens a colour dialog (with alpha). 0xAARRGGBB.
class ColorButton final : public QToolButton {
    Q_OBJECT

public:
    explicit ColorButton(QWidget* parent = nullptr);
    void setColor(quint32 argb);
    [[nodiscard]] quint32 color() const noexcept { return m_color; }

signals:
    void colorChanged(quint32 argb);

private:
    void updateIcon();
    quint32 m_color = 0xFFFFFFFF;
};

/// Spin box for editing: emits only when the user commits (Enter, focus
/// out, arrow/wheel step), never while typing, and has a sensible width.
[[nodiscard]] QDoubleSpinBox* makeSpin(QWidget* parent, double min, double max, int decimals, double step,
                                       const QString& suffix = {});

/// Sets the value without emitting signals, only if it differs (keeps the
/// cursor and selection of a box the user is looking at).
void setQuietly(QDoubleSpinBox* box, double value);

} // namespace destiny::ui
