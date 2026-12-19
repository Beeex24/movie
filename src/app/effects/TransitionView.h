#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/TimelineEdit.h"
#endif

#include <QWidget>

#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;

namespace destiny::ui {

class AppSession;
class ParamEditor;

/// "シーンチェンジ" of the selected visual object: the transition from the
/// previous clip of its track into this one (Clip::transitionIn). Type,
/// length and the parameters generated from the transition's descriptor.
/// Every change is one undo step.
///
/// Object names (tests): "fxt.type", "fxt.duration", "fxt.note", "fxt.<param key>".
class TransitionView final : public QWidget {
    Q_OBJECT

public:
    explicit TransitionView(AppSession& session, QWidget* parent = nullptr);

    void showClip(std::optional<model::ClipId> clip);
    void refresh();

    /// Sets the transition type ("" = none) like choosing it in the list.
    bool setType(const std::string& type);
    bool setDurationSeconds(double seconds);

private:
    [[nodiscard]] const model::Clip* currentClip() const;
    [[nodiscard]] bool editable() const;
    void rebuildParams(const model::Clip& clip);
    bool commit(const QString& label, const std::string& mergeKey,
                const std::function<model::EditResult(model::Timeline&)>& fn);

    AppSession& m_session;
    std::optional<model::ClipId> m_clip;
    std::string m_shownType; ///< type the parameter editors were built for
    QComboBox* m_type = nullptr;
    QDoubleSpinBox* m_duration = nullptr;
    QLabel* m_frames = nullptr;
    QLabel* m_note = nullptr;
    QWidget* m_paramsHost = nullptr;
    QFormLayout* m_params = nullptr;
    std::vector<ParamEditor*> m_editors;
};

} // namespace destiny::ui
