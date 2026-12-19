#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QDialog>

#include <string>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace destiny::ui {

/// "エフェクトを追加" browser: search box, effects grouped by category
/// (only those that apply to the object kind) and a description of the
/// selected effect. Double click or Enter adds it.
///
/// Object names (tests): "fxbrowser.search", "fxbrowser.tree",
/// "fxbrowser.description", "fxbrowser.add".
class EffectBrowser final : public QDialog {
    Q_OBJECT

public:
    explicit EffectBrowser(model::ClipKind kind, QWidget* parent = nullptr);

    /// Filters by name, description, id and category (name matches first).
    void setQuery(const QString& query);
    /// Selects an effect by id; false if it is not listed.
    bool select(const std::string& type);
    /// The selected effect id, empty when a category (or nothing) is selected.
    [[nodiscard]] std::string selectedType() const;
    /// Number of effects currently listed.
    [[nodiscard]] int visibleCount() const;

protected:
    /// Up/Down in the search box move through the list.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuild();
    void showDescription();

    model::ClipKind m_kind;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_description = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace destiny::ui
