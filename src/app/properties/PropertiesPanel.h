#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/TimelineEdit.h"
#endif

#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <string>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFontComboBox;
class QGroupBox;
class QLabel;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QToolButton;

namespace destiny::ui {
class CameraProperties;
class CustomObjectProperties;
class LinkProperties;
}

namespace destiny::ui {

class AppSession;
class ColorButton;
class KeyframeButton;

/// "プロパティ" panel: edits the selected object.
///
/// Sections appear depending on the object: timing (all), layout and fades
/// (visual), audio (video with sound / audio), text style (text). Every
/// change is one undo step; repeated changes of the same field in a row
/// (spin box steps, dragging a value) merge into one step.
/// Controls have object names "prop.<field>" (used by tests).
class PropertiesPanel final : public QWidget {
    Q_OBJECT

public:
    explicit PropertiesPanel(AppSession& session, QWidget* parent = nullptr);

    /// The clip whose properties are shown, if any.
    [[nodiscard]] std::optional<Uuid> shownClip() const { return m_clip; }

private:
    void buildTiming(QWidget* host);
    void buildTransform(QWidget* host);
    void buildFade(QWidget* host);
    void buildAudio(QWidget* host);
    void buildText(QWidget* host);

    void reload();
    [[nodiscard]] const model::Clip* clip() const;
    [[nodiscard]] std::optional<Uuid> linkedAudio() const;
    void commit(const QString& label, const std::string& field,
                const std::function<model::EditResult(model::Timeline&)>& fn);
    void commitTransform(const std::string& field, const std::function<void(model::Transform&)>& change);
    /// Clip-relative frame at the playhead (inside the clip).
    [[nodiscard]] std::int64_t localFrame() const;
    /// Placement as seen at the playhead (keyframes evaluated).
    [[nodiscard]] model::Transform currentTransform() const;
    /// Wraps a value control with its keyframe button.
    QWidget* withKey(QWidget* control, KeyframeButton* key);
    void commitText(const std::string& field, const std::function<void(std::string&, model::TextStyle&)>& change);

    AppSession& m_session;
    std::optional<Uuid> m_clip;

    QStackedWidget* m_pages = nullptr;
    QLabel* m_multiLabel = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_subtitle = nullptr;
    QLabel* m_lockNote = nullptr;

    QGroupBox* m_timing = nullptr;
    QSpinBox* m_start = nullptr;
    QSpinBox* m_length = nullptr;
    QLabel* m_timingInfo = nullptr;

    CameraProperties* m_camera = nullptr;
    CustomObjectProperties* m_custom = nullptr;
    LinkProperties* m_link = nullptr;
    QGroupBox* m_transform = nullptr;
    QDoubleSpinBox* m_x = nullptr;
    QDoubleSpinBox* m_y = nullptr;
    QDoubleSpinBox* m_scaleX = nullptr;
    QDoubleSpinBox* m_scaleY = nullptr;
    QCheckBox* m_keepAspect = nullptr;
    QDoubleSpinBox* m_width = nullptr;
    QDoubleSpinBox* m_height = nullptr;
    QLabel* m_widthLabel = nullptr;
    QLabel* m_heightLabel = nullptr;
    QDoubleSpinBox* m_rotation = nullptr;
    QLabel* m_rotationLabel = nullptr;
    QDoubleSpinBox* m_opacity = nullptr;
    // Extended (3D) drawing
    QComboBox* m_renderMode = nullptr;
    QComboBox* m_blendMode = nullptr; ///< 合成モード
    QComboBox* m_trackMatte = nullptr; ///< トラックマット
    QCheckBox* m_matteKeep = nullptr;
    QDoubleSpinBox* m_z = nullptr;
    QDoubleSpinBox* m_scaleZ = nullptr;
    QDoubleSpinBox* m_rotationX = nullptr;
    QDoubleSpinBox* m_rotationY = nullptr;
    QDoubleSpinBox* m_anchorX = nullptr;
    QDoubleSpinBox* m_anchorY = nullptr;
    QDoubleSpinBox* m_anchorZ = nullptr;
    QCheckBox* m_cameraExcluded = nullptr;
    QLabel* m_cameraStatus = nullptr; ///< which camera films the object at the playhead
    std::vector<QWidget*> m_extendedRows; ///< form fields shown only for extended drawing
    /// Keyframe buttons by animatable path (placement and volume).
    std::map<std::string, KeyframeButton*> m_keys;

    QGroupBox* m_fade = nullptr;
    QDoubleSpinBox* m_fadeIn = nullptr;
    QDoubleSpinBox* m_fadeOut = nullptr;

    QGroupBox* m_audio = nullptr;
    QCheckBox* m_audioEnabled = nullptr;
    QDoubleSpinBox* m_volume = nullptr;

    QGroupBox* m_text = nullptr;
    QPlainTextEdit* m_textEdit = nullptr;
    QTimer* m_textCommit = nullptr;
    QFontComboBox* m_font = nullptr;
    QDoubleSpinBox* m_fontSize = nullptr;
    QToolButton* m_bold = nullptr;
    QToolButton* m_italic = nullptr;
    ColorButton* m_color = nullptr;
    QComboBox* m_align = nullptr;
    QDoubleSpinBox* m_lineSpacing = nullptr;
    QDoubleSpinBox* m_letterSpacing = nullptr;
    QCheckBox* m_outline = nullptr;
    ColorButton* m_outlineColor = nullptr;
    QDoubleSpinBox* m_outlineWidth = nullptr;
    QCheckBox* m_shadow = nullptr;
    ColorButton* m_shadowColor = nullptr;
    QDoubleSpinBox* m_shadowX = nullptr;
    QDoubleSpinBox* m_shadowY = nullptr;
    QDoubleSpinBox* m_shadowBlur = nullptr;
    QCheckBox* m_background = nullptr;
    QCheckBox* m_autoScroll = nullptr;
    QComboBox* m_decoration = nullptr; ///< 文字の装飾
    QCheckBox* m_fill = nullptr;
    ColorButton* m_backgroundColor = nullptr;
    QDoubleSpinBox* m_backgroundPadding = nullptr;
};

} // namespace destiny::ui
