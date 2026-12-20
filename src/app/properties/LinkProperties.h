#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QGroupBox>

#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;

namespace destiny::ui {

class AppSession;
class KeyframeButton;

/// 親子関係 and パスに沿って移動 of a visual object: the parent (another
/// object whose position, rotation and scale this one follows) and the
/// shape whose outline it moves along (with the progress, keyframeable,
/// and turning along the path). Every change is one undo step.
class LinkProperties final : public QGroupBox {
    Q_OBJECT

public:
    explicit LinkProperties(AppSession& session, QWidget* parent = nullptr);

    /// The object to show (nullopt or not visual: hidden).
    void showClip(const std::optional<Uuid>& clip);

private:
    void reload();
    void commitParent();
    void commitPath();

    AppSession& m_session;
    std::optional<Uuid> m_clip;
    QComboBox* m_parent = nullptr;
    QComboBox* m_path = nullptr;
    QDoubleSpinBox* m_progress = nullptr;
    KeyframeButton* m_progressKey = nullptr;
    QCheckBox* m_orient = nullptr;
};

/// The name shown for an object in lists (text: its first line).
[[nodiscard]] QString objectDisplayName(const model::Clip& clip);

} // namespace destiny::ui
