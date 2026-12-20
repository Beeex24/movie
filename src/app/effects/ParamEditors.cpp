#include "ParamEditors.h"

#include "CurveWidget.h"

#include "keyframes/KeyframeButton.h"
#include "keyframes/MotionButton.h"
#include "media/Paths.h"
#include "properties/PropertyWidgets.h"

#include "destiny/model/Animate.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QPushButton>
#include <QVBoxLayout>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

using namespace destiny::model;

quint32 rgbaToArgb(std::uint32_t rgba) noexcept
{
    return static_cast<quint32>((rgba >> 8) | ((rgba & 0xFFu) << 24));
}

std::uint32_t argbToRgba(quint32 argb) noexcept
{
    return static_cast<std::uint32_t>((argb << 8) | (argb >> 24));
}

namespace {

QString suffixFor(const std::string& unit)
{
    if (unit.empty()) {
        return {};
    }
    const QString u = fromUtf8(unit);
    return u == QStringLiteral("°") ? u : QStringLiteral(" ") + u;
}

QHBoxLayout* row(QWidget* w)
{
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    return h;
}

/// A spin box (optionally with a slider) for one numeric value, plus its
/// keyframe button when the parameter can be animated.
class NumberField {
public:
    NumberField(AppSession& session, const EffectParamInfo& p, const ClipId& clip, const EffectId& effect,
                const std::string& numericKey, const QString& name, bool withSlider, const ParamEditHooks& hooks,
                bool editable, QWidget* parent, QHBoxLayout* layout)
        : m_key(numericKey)
    {
        const bool integer = p.type == EffectParamType::Integer;
        const int decimals = integer ? 0 : p.decimals;
        const double step = integer ? std::max(1.0, std::round(p.step)) : p.step;
        m_spin = makeSpin(parent, p.min, p.max, decimals, step, suffixFor(p.unit));
        m_spin->setObjectName(name);
        m_spin->setEnabled(editable);
        m_spin->setToolTip(QObject::tr("既定値: %1").arg(numericKey.ends_with(".y") ? p.defaultY : p.defaultValue));
        auto setNumber = hooks.setNumber;
        const std::string key = numericKey;
        QObject::connect(m_spin, &QDoubleSpinBox::valueChanged, m_spin,
                         [setNumber, key](double v) { setNumber(key, v); });
        if (withSlider) {
            // The slider works in steps of the box's precision (at most 10000 positions).
            m_scale = std::pow(10.0, decimals);
            while ((p.max - p.min) * m_scale > 10000.0 && m_scale > 1e-6) {
                m_scale /= 10.0;
            }
            m_min = p.min;
            m_slider = new QSlider(Qt::Horizontal, parent);
            m_slider->setObjectName(name + QStringLiteral(".slider"));
            m_slider->setRange(0, static_cast<int>(std::lround((p.max - p.min) * m_scale)));
            m_slider->setEnabled(editable);
            m_slider->setMinimumWidth(60);
            QSlider* slider = m_slider;
            QDoubleSpinBox* spin = m_spin;
            const double scale = m_scale;
            const double min = m_min;
            // Dragging edits continuously (one undo step: the merge key is per value).
            QObject::connect(slider, &QSlider::valueChanged, slider, [spin, scale, min](int pos) {
                spin->setValue(min + pos / scale);
            });
            layout->addWidget(m_slider, 3);
        }
        layout->addWidget(m_spin, 2);
        if (p.keyframeable()) {
            m_keyButton = new KeyframeButton(session, parent);
            m_keyButton->setObjectName(name + QStringLiteral(".key"));
            m_keyButton->setTarget(clip, param::effect(effect, numericKey));
            m_keyButton->setEnabled(editable);
            layout->addWidget(m_keyButton);
            auto* motion = new MotionButton(session, m_keyButton, parent);
            motion->setEnabled(editable);
            layout->addWidget(motion);
        }
    }

    void show(const Effect& e) const
    {
        const double v = e.value(m_key);
        setQuietly(m_spin, v);
        if (m_slider) {
            const QSignalBlocker block(m_slider);
            m_slider->setValue(static_cast<int>(std::lround((v - m_min) * m_scale)));
        }
    }

private:
    std::string m_key;
    QDoubleSpinBox* m_spin = nullptr;
    QSlider* m_slider = nullptr;
    KeyframeButton* m_keyButton = nullptr;
    double m_scale = 1.0;
    double m_min = 0.0;
};

class NumberEditor final : public ParamEditor {
public:
    NumberEditor(AppSession& s, const EffectParamInfo& p, const ClipId& clip, const EffectId& effect, const QString& name,
                 const ParamEditHooks& hooks, bool editable, QWidget* parent)
        : ParamEditor(parent),
          m_field(s, p, clip, effect, p.key, name, p.ui == ParamUi::Slider, hooks, editable, this, row(this))
    {
    }
    void showValues(const Effect& e) override { m_field.show(e); }

private:
    NumberField m_field;
};

class PointEditor final : public ParamEditor {
public:
    PointEditor(AppSession& s, const EffectParamInfo& p, const ClipId& clip, const EffectId& effect, const QString& name,
                const ParamEditHooks& hooks, bool editable, QWidget* parent)
        : ParamEditor(parent)
    {
        auto* h = row(this);
        h->addWidget(new QLabel(QStringLiteral("X"), this));
        m_x.emplace(s, p, clip, effect, p.key + ".x", name + QStringLiteral(".x"), false, hooks, editable, this, h);
        h->addSpacing(6);
        h->addWidget(new QLabel(QStringLiteral("Y"), this));
        m_y.emplace(s, p, clip, effect, p.key + ".y", name + QStringLiteral(".y"), false, hooks, editable, this, h);
    }
    void showValues(const Effect& e) override
    {
        m_x->show(e);
        m_y->show(e);
    }

private:
    std::optional<NumberField> m_x;
    std::optional<NumberField> m_y;
};

class BoolEditor final : public ParamEditor {
public:
    BoolEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
               QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        m_box = new QCheckBox(fromUtf8(p.label), this);
        m_box->setObjectName(name);
        m_box->setEnabled(editable);
        row(this)->addWidget(m_box);
        auto setNumber = hooks.setNumber;
        const std::string key = p.key;
        connect(m_box, &QCheckBox::toggled, this, [setNumber, key](bool on) { setNumber(key, on ? 1.0 : 0.0); });
    }
    void showValues(const Effect& e) override
    {
        const bool on = e.value(m_key) >= 0.5;
        if (m_box->isChecked() != on) {
            const QSignalBlocker block(m_box);
            m_box->setChecked(on);
        }
    }

private:
    std::string m_key;
    QCheckBox* m_box = nullptr;
};

class ChoiceEditor final : public ParamEditor {
public:
    ChoiceEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
                 QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        m_combo = new QComboBox(this);
        m_combo->setObjectName(name);
        for (const auto& c : p.choices) {
            m_combo->addItem(fromUtf8(c));
        }
        m_combo->setEnabled(editable);
        row(this)->addWidget(m_combo, 1);
        auto setNumber = hooks.setNumber;
        const std::string key = p.key;
        connect(m_combo, &QComboBox::currentIndexChanged, this,
                [setNumber, key](int i) { setNumber(key, static_cast<double>(i)); });
    }
    void showValues(const Effect& e) override
    {
        const int i = static_cast<int>(std::lround(e.value(m_key)));
        if (m_combo->currentIndex() != i) {
            const QSignalBlocker block(m_combo);
            m_combo->setCurrentIndex(i);
        }
    }

private:
    std::string m_key;
    QComboBox* m_combo = nullptr;
};

class ColorEditor final : public ParamEditor {
public:
    ColorEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
                QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        m_button = new ColorButton(this);
        m_button->setObjectName(name);
        m_button->setEnabled(editable);
        auto* h = row(this);
        h->addWidget(m_button);
        h->addStretch(1);
        auto setNumber = hooks.setNumber;
        const std::string key = p.key;
        connect(m_button, &ColorButton::colorChanged, this,
                [setNumber, key](quint32 argb) { setNumber(key, static_cast<double>(argbToRgba(argb))); });
    }
    void showValues(const Effect& e) override
    {
        m_button->setColor(rgbaToArgb(static_cast<std::uint32_t>(e.value(m_key))));
    }

private:
    std::string m_key;
    ColorButton* m_button = nullptr;
};

class TextEditor final : public ParamEditor {
public:
    TextEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
               QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        m_edit = new QLineEdit(this);
        m_edit->setObjectName(name);
        m_edit->setEnabled(editable);
        row(this)->addWidget(m_edit, 1);
        auto setText = hooks.setText;
        const std::string key = p.key;
        QLineEdit* edit = m_edit;
        connect(m_edit, &QLineEdit::editingFinished, this, [setText, key, edit, this] {
            const QByteArray utf8 = edit->text().toUtf8();
            std::string value(utf8.constData(), static_cast<std::size_t>(utf8.size()));
            if (value != m_shown) {
                setText(key, value);
            }
        });
    }
    void showValues(const Effect& e) override
    {
        m_shown = e.textValue(m_key);
        if (!m_edit->hasFocus()) { // never overwrite what the user is typing
            const QString t = fromUtf8(m_shown);
            if (m_edit->text() != t) {
                m_edit->setText(t);
            }
        }
    }

private:
    std::string m_key;
    std::string m_shown;
    QLineEdit* m_edit = nullptr;
};

/// Text parameter holding a file path: line edit + 参照….
class FileEditor final : public ParamEditor {
public:
    FileEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
               QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        m_edit = new QLineEdit(this);
        m_edit->setObjectName(name);
        m_edit->setEnabled(editable);
        m_edit->setPlaceholderText(QObject::tr("ファイルを選んでください"));
        auto* browse = new QPushButton(QObject::tr("参照…"), this);
        browse->setObjectName(name + QStringLiteral(".browse"));
        browse->setEnabled(editable);
        QHBoxLayout* line = row(this);
        line->addWidget(m_edit, 1);
        line->addWidget(browse);
        auto setText = hooks.setText;
        const std::string key = p.key;
        QLineEdit* edit = m_edit;
        auto commit = [setText, key, this](const QString& text) {
            const QByteArray utf8 = text.toUtf8();
            std::string value(utf8.constData(), static_cast<std::size_t>(utf8.size()));
            if (value != m_shown) {
                setText(key, value);
            }
        };
        connect(m_edit, &QLineEdit::editingFinished, this, [commit, edit] { commit(edit->text()); });
        const QString filter = fromUtf8(p.fileFilter);
        connect(browse, &QPushButton::clicked, this, [this, commit, filter] {
            const QString file = QFileDialog::getOpenFileName(this, QObject::tr("ファイルを選ぶ"), m_edit->text(),
                                                              filter + QStringLiteral(";;") + QObject::tr("すべてのファイル (*)"));
            if (!file.isEmpty()) {
                m_edit->setText(file);
                commit(file);
            }
        });
    }
    void showValues(const Effect& e) override
    {
        m_shown = e.textValue(m_key);
        if (!m_edit->hasFocus() && m_edit->text() != fromUtf8(m_shown)) {
            m_edit->setText(fromUtf8(m_shown));
        }
    }

private:
    std::string m_key;
    std::string m_shown;
    QLineEdit* m_edit = nullptr;
};

/// Text parameter holding a tone curve.
class CurveEditor final : public ParamEditor {
public:
    CurveEditor(const EffectParamInfo& p, const QString& name, const ParamEditHooks& hooks, bool editable,
                QWidget* parent)
        : ParamEditor(parent), m_key(p.key)
    {
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        m_curve = new CurveWidget(this);
        m_curve->setObjectName(name);
        m_curve->setEnabled(editable);
        const QColor colors[] = {QColor(0xE8, 0xE8, 0xE8), QColor(0xFF, 0x60, 0x60), QColor(0x60, 0xE0, 0x70),
                                 QColor(0x60, 0x9C, 0xFF)};
        m_curve->setCurveColor(p.key == "red" ? colors[1] : p.key == "green" ? colors[2] : p.key == "blue" ? colors[3] : colors[0]);
        v->addWidget(m_curve);
        auto* reset = new QPushButton(QObject::tr("直線に戻す"), this);
        reset->setObjectName(name + QStringLiteral(".reset"));
        reset->setEnabled(editable);
        v->addWidget(reset, 0, Qt::AlignRight);
        auto setText = hooks.setText;
        const std::string key = p.key;
        QObject::connect(m_curve, &CurveWidget::edited, this,
                         [setText, key](const std::vector<std::pair<double, double>>& pts) {
                             setText(key, model::formatCurvePoints(pts));
                         });
        QObject::connect(reset, &QPushButton::clicked, this, [setText, key] { setText(key, model::kIdentityCurve); });
    }
    void showValues(const Effect& e) override
    {
        m_curve->setPoints(model::parseCurvePoints(e.textValue(m_key, model::kIdentityCurve)));
    }

private:
    std::string m_key;
    CurveWidget* m_curve = nullptr;
};

} // namespace

ParamEditor* createParamEditor(AppSession& session, const EffectParamInfo& p, const ClipId& clip,
                               const EffectId& effect, const QString& name, ParamEditHooks hooks, bool editable,
                               QWidget* parent)
{
    ParamEditor* editor = nullptr;
    switch (p.type) {
    case EffectParamType::Number:
    case EffectParamType::Integer:
        editor = new NumberEditor(session, p, clip, effect, name, hooks, editable, parent);
        break;
    case EffectParamType::Point: editor = new PointEditor(session, p, clip, effect, name, hooks, editable, parent); break;
    case EffectParamType::Bool: editor = new BoolEditor(p, name, hooks, editable, parent); break;
    case EffectParamType::Choice: editor = new ChoiceEditor(p, name, hooks, editable, parent); break;
    case EffectParamType::Color: editor = new ColorEditor(p, name, hooks, editable, parent); break;
    case EffectParamType::Text:
        if (p.ui == model::ParamUi::Curve) {
            editor = new CurveEditor(p, name, hooks, editable, parent);
        } else if (p.ui == model::ParamUi::File) {
            editor = new FileEditor(p, name, hooks, editable, parent);
        } else {
            editor = new TextEditor(p, name, hooks, editable, parent);
        }
        break;
    }
    if (editor && !p.description.empty()) {
        editor->setToolTip(fromUtf8(p.description));
    }
    return editor;
}

} // namespace destiny::ui
