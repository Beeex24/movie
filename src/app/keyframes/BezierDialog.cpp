#include "BezierDialog.h"

#include "properties/PropertyWidgets.h"
#include "theme/Theme.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace destiny::ui {

namespace {

struct Preset {
    const char* name;
    model::BezierHandles handles;
};

const Preset kPresets[] = {
    {"なめらか（ease）", {0.25, 0.1, 0.25, 1.0}},
    {"ゆっくり始まる（ease-in）", {0.42, 0.0, 1.0, 1.0}},
    {"ゆっくり終わる（ease-out）", {0.0, 0.0, 0.58, 1.0}},
    {"両端がゆっくり（ease-in-out）", {0.42, 0.0, 0.58, 1.0}},
    {"行き過ぎて戻る", {0.34, 1.56, 0.64, 1.0}},
    {"少し下がってから進む", {0.36, -0.4, 0.6, 1.0}},
};

/// Draws the curve: time to the right, value upwards, the unit square framed.
class CurveView final : public QWidget {
public:
    CurveView(const BezierDialog& dialog, QWidget* parent) : QWidget(parent), m_dialog(dialog)
    {
        setMinimumSize(220, 200);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const auto& c = darkColors();
        p.fillRect(rect(), c.base);
        // y from -0.5 to 1.5 so overshoot stays visible.
        const QRectF box(16, 16, width() - 32.0, height() - 32.0);
        auto at = [&](double x, double y) {
            return QPointF(box.left() + x * box.width(), box.bottom() - (y + 0.5) / 2.0 * box.height());
        };
        p.setPen(QPen(c.border, 1));
        p.drawRect(QRectF(at(0, 1), at(1, 0)));
        const model::BezierHandles h = m_dialog.handles();
        p.setPen(QPen(c.textMuted, 1, Qt::DashLine));
        p.drawLine(at(0, 0), at(h[0], h[1]));
        p.drawLine(at(1, 1), at(h[2], h[3]));
        QPainterPath path(at(0, 0));
        for (int i = 1; i <= 100; ++i) {
            const double t = i / 100.0;
            path.lineTo(at(t, model::bezierEase(h, t)));
        }
        p.setPen(QPen(c.accent, 2));
        p.drawPath(path);
        p.setBrush(c.accent);
        p.setPen(Qt::NoPen);
        p.drawEllipse(at(h[0], h[1]), 4, 4);
        p.drawEllipse(at(h[2], h[3]), 4, 4);
    }

private:
    const BezierDialog& m_dialog;
};

} // namespace

BezierDialog::BezierDialog(const model::BezierHandles& handles, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("ベジェ曲線"));
    auto* layout = new QVBoxLayout(this);
    m_presets = new QComboBox(this);
    m_presets->setObjectName(QStringLiteral("bezier.preset"));
    m_presets->addItem(tr("（プリセットを選ぶ）"));
    for (const Preset& pr : kPresets) {
        m_presets->addItem(tr(pr.name));
    }
    layout->addWidget(m_presets);
    m_curve = new CurveView(*this, this);
    layout->addWidget(m_curve, 1);
    auto* form = new QFormLayout;
    const char* labels[] = {"制御点 1 の時間", "制御点 1 の値", "制御点 2 の時間", "制御点 2 の値"};
    for (int i = 0; i < 4; ++i) {
        const bool time = i % 2 == 0;
        m_spins[static_cast<std::size_t>(i)] = makeSpin(this, time ? 0.0 : -2.0, time ? 1.0 : 3.0, 2, 0.05);
        m_spins[static_cast<std::size_t>(i)]->setObjectName(QStringLiteral("bezier.%1").arg(i));
        form->addRow(tr(labels[i]), m_spins[static_cast<std::size_t>(i)]);
        connect(m_spins[static_cast<std::size_t>(i)], &QDoubleSpinBox::valueChanged, m_curve,
                qOverload<>(&QWidget::update));
    }
    layout->addLayout(form);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_presets, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i > 0) {
            setHandles(kPresets[i - 1].handles);
        }
    });
    setHandles(handles);
}

void BezierDialog::setHandles(const model::BezierHandles& h)
{
    for (std::size_t i = 0; i < 4; ++i) {
        const QSignalBlocker b(m_spins[i]);
        m_spins[i]->setValue(h[i]);
    }
    m_curve->update();
}

model::BezierHandles BezierDialog::handles() const
{
    return {m_spins[0]->value(), m_spins[1]->value(), m_spins[2]->value(), m_spins[3]->value()};
}

} // namespace destiny::ui
