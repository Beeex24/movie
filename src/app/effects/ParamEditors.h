#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Effect.h"
#include "destiny/model/Project.h"
#endif

#include <QWidget>

#include <functional>
#include <string>

namespace destiny::ui {

class AppSession;

/// What an editor does when the user commits a value. The stack view turns
/// these into undoable edits (keyframe-aware for numbers).
struct ParamEditHooks {
    /// `numericKey` is the parameter key, or "<key>.x"/"<key>.y" for points.
    std::function<void(const std::string& numericKey, double value)> setNumber;
    std::function<void(const std::string& key, const std::string& value)> setText;
};

/// Editor for one effect parameter, generated from its descriptor.
class ParamEditor : public QWidget {
    Q_OBJECT

public:
    using QWidget::QWidget;
    /// Shows `effect`'s values (keyframes already evaluated at the playhead)
    /// without emitting edits and without disturbing a box being typed in.
    virtual void showValues(const model::Effect& effect) = 0;
};

/// Builds the widget for a descriptor:
///
///   Number/Integer, ui Slider  : slider + spin box (+ keyframe button)
///   Number/Integer, ui SpinBox : spin box (+ keyframe button)
///   Bool                       : check box
///   Choice                     : combo box
///   Color                      : colour swatch (with alpha)
///   Point                      : X and Y spin boxes (each with a keyframe button)
///   Text                       : line edit (committed on Enter / focus out)
///
/// Object names (tests): `<name>` for the main control, `<name>.slider`,
/// `<name>.key`, and `<name>.x` / `<name>.y` (+ `.key`) for points.
[[nodiscard]] ParamEditor* createParamEditor(AppSession& session, const model::EffectParamInfo& param,
                                             const model::ClipId& clip, const model::EffectId& effect,
                                             const QString& name, ParamEditHooks hooks, bool editable,
                                             QWidget* parent);

/// model colour 0xRRGGBBAA <-> Qt 0xAARRGGBB.
[[nodiscard]] quint32 rgbaToArgb(std::uint32_t rgba) noexcept;
[[nodiscard]] std::uint32_t argbToRgba(quint32 argb) noexcept;

} // namespace destiny::ui
