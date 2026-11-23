#pragma once

#include <QList>
#include <QWidget>

class QAction;
class QHBoxLayout;

namespace destiny::ui {

/// Thin tool strip at the top of a panel. nullptr entries become separators.
class PanelHeader final : public QWidget {
    Q_OBJECT

public:
    explicit PanelHeader(const QList<QAction*>& actions, QWidget* parent = nullptr);

    /// Adds a widget right-aligned (after a stretch), e.g. a timecode label.
    void addTrailingWidget(QWidget* widget);

private:
    QHBoxLayout* m_layout = nullptr;
};

} // namespace destiny::ui
