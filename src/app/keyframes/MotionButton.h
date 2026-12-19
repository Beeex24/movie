#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Animate.h"
#endif

#include <QDialog>
#include <QToolButton>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QMenu;
class QSpinBox;

namespace destiny::ui {

class AppSession;
class KeyframeButton;

/// Japanese name of a motion mode, as in AviUtl's list (直線移動 ...), and the
/// short form shown on MotionButton (直線 ...).
[[nodiscard]] QString motionModeName(model::MotionMode mode);
[[nodiscard]] QString motionModeShortName(model::MotionMode mode);
/// True for values that are angles (回転 is offered for them).
[[nodiscard]] bool isAnglePath(std::string_view path);

/// The 移動方法 button next to a keyframe diamond (AviUtl's track button):
/// shows how the value moves and opens the list of motion modes
///   移動無し / 直線移動 / 加減速移動 / 曲線移動 / 瞬間移動 / 中間点無視 /
///   移動量指定 / ランダム移動 / 反復移動 / 補間移動 / 回転 /
///   キーフレームごとの補間, 加速, 減速, 設定…
/// Choosing a mode for a value that does not move yet starts a move from
/// the object's first to its last frame (point to point). X, Y and Z of a
/// position share one mode. Every choice is one undo step.
class MotionButton final : public QToolButton {
    Q_OBJECT

public:
    /// Follows the target of `key` (its clip and value).
    MotionButton(AppSession& session, KeyframeButton* key, QWidget* parent = nullptr);

    /// Builds the menu (also used by tests).
    void populateMenu(QMenu& menu);
    /// Applies a motion to the value (also used by tests).
    void apply(const model::Motion& motion);

private:
    void refresh();
    void openMenu();
    void editSettings();
    [[nodiscard]] const model::Clip* clip() const;
    [[nodiscard]] const model::Animation* animation() const;

    AppSession& m_session;
    KeyframeButton* m_key;
};

/// Settings of 移動量指定 / ランダム移動 / 反復移動.
class MotionDialog final : public QDialog {
    Q_OBJECT

public:
    /// `fps`: frames per second, to show amounts per second.
    MotionDialog(const model::Motion& motion, double fps, QWidget* parent = nullptr);
    [[nodiscard]] model::Motion motion() const;

private:
    model::Motion m_motion;
    QDoubleSpinBox* m_amount = nullptr;
    QLabel* m_perSecond = nullptr;
    QSpinBox* m_interval = nullptr;
    QSpinBox* m_seed = nullptr;
    QCheckBox* m_smooth = nullptr;
};

} // namespace destiny::ui
