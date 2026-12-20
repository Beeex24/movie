#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QGroupBox>

#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QFormLayout;
class QLabel;

namespace destiny::ui {

class AppSession;
class ParamEditor;

/// Settings of a custom object (カスタムオブジェクト): which generator draws
/// it (built-in or a Lua script) and its values, generated from the
/// generator's descriptor like effect settings (numbers can have keyframes
/// and 移動方法). Every change is one undo step.
class CustomObjectProperties final : public QGroupBox {
    Q_OBJECT

public:
    explicit CustomObjectProperties(AppSession& session, QWidget* parent = nullptr);

    /// The custom object to show (nullopt: none).
    void showClip(const std::optional<Uuid>& clip);

private:
    void reload();
    void rebuild(const model::Clip& clip);
    [[nodiscard]] const model::Clip* clip() const;

    AppSession& m_session;
    std::optional<Uuid> m_clip;
    QComboBox* m_type = nullptr;
    QLabel* m_description = nullptr;
    QWidget* m_editorsHost = nullptr;
    QFormLayout* m_form = nullptr;
    std::vector<ParamEditor*> m_editors;
    std::string m_builtFor; ///< generator id + type the editors were built for
};

} // namespace destiny::ui
