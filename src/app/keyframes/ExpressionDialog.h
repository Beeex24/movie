#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QDialog>

#include <string>

class QLabel;
class QPlainTextEdit;

namespace destiny::ui {

class AppSession;

/// Edits the エクスプレッション of one animatable value. Shows whether it
/// compiles and what it gives at the playhead while typing; OK applies it
/// (one undo step), 削除 removes it.
class ExpressionDialog final : public QDialog {
    Q_OBJECT

public:
    ExpressionDialog(AppSession& session, model::ClipId clip, std::string path, QWidget* parent = nullptr);

    [[nodiscard]] QString code() const;
    void setCode(const QString& code); ///< for tests
    [[nodiscard]] QString status() const; ///< the result / error line (tests)
    /// Applies the code to the document; false (and a message) when refused.
    bool apply();

private:
    void check();

    AppSession& m_session;
    model::ClipId m_clip;
    std::string m_path;
    QPlainTextEdit* m_edit = nullptr;
    QLabel* m_status = nullptr;
};

} // namespace destiny::ui
