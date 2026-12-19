#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Keyframe.h"
#endif

#include <QDialog>

#include <array>

class QComboBox;
class QDoubleSpinBox;

namespace destiny::ui {

/// Edits the two control points of a Bezier keyframe curve (x1, y1, x2, y2;
/// like CSS cubic-bezier), with presets and a drawing of the curve.
class BezierDialog final : public QDialog {
    Q_OBJECT

public:
    explicit BezierDialog(const model::BezierHandles& handles, QWidget* parent = nullptr);

    [[nodiscard]] model::BezierHandles handles() const;

private:
    void setHandles(const model::BezierHandles& h);

    std::array<QDoubleSpinBox*, 4> m_spins{};
    QComboBox* m_presets = nullptr;
    QWidget* m_curve = nullptr;
};

} // namespace destiny::ui
