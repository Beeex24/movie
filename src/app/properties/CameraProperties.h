#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QGroupBox>

#include <functional>
#include <map>
#include <optional>
#include <string>

class QCheckBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QSpinBox;

namespace destiny::ui {

class AppSession;
class KeyframeButton;

/// Settings of a camera control object (カメラ制御): position, rotation,
/// focal length / angle of view, zoom and the target. Shown by the
/// properties panel for camera objects; every change is one undo step
/// (repeated changes of one field merge, like the other properties).
class CameraProperties final : public QGroupBox {
    Q_OBJECT

public:
    explicit CameraProperties(AppSession& session, QWidget* parent = nullptr);

    /// The camera object to show (nullopt: none).
    void showClip(const std::optional<Uuid>& clip);

private:
    void reload();
    void change(const std::string& field, const std::function<void(model::CameraSettings&)>& fn);
    /// `control` with a keyframe button for `path` beside it.
    QWidget* withKey(QWidget* control, const char* path);
    [[nodiscard]] std::int64_t localFrame(const model::Clip& clip) const;

    AppSession& m_session;
    std::optional<Uuid> m_clip;
    QFormLayout* m_form = nullptr;
    QDoubleSpinBox* m_x = nullptr;
    QDoubleSpinBox* m_y = nullptr;
    QDoubleSpinBox* m_z = nullptr;
    QDoubleSpinBox* m_rotationX = nullptr;
    QDoubleSpinBox* m_rotationY = nullptr;
    QDoubleSpinBox* m_rotationZ = nullptr;
    QLabel* m_rotationZLabel = nullptr;
    QDoubleSpinBox* m_focal = nullptr;
    QDoubleSpinBox* m_fieldOfView = nullptr;
    QDoubleSpinBox* m_zoom = nullptr;
    QCheckBox* m_useTarget = nullptr;
    QDoubleSpinBox* m_targetX = nullptr;
    QDoubleSpinBox* m_targetY = nullptr;
    QDoubleSpinBox* m_targetZ = nullptr;
    QSpinBox* m_targetLayers = nullptr;
    QLabel* m_note = nullptr;
    std::multimap<std::string, KeyframeButton*> m_keys; ///< by animatable path
};

} // namespace destiny::ui
