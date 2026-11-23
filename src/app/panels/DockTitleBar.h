#pragma once

#include "theme/Icons.h"

#include <QWidget>

class QDockWidget;
class QLabel;

namespace destiny::ui {

/// Custom dock title bar: icon + title + float/close buttons drawn with the
/// app's own icon set (Fusion's default dock buttons are unreadable on a
/// dark palette). Dragging and double-click-to-float are still handled by
/// QDockWidget because this widget does not consume those mouse events.
class DockTitleBar final : public QWidget {
    Q_OBJECT

public:
    DockTitleBar(QDockWidget* dock, IconId icon);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

private:
    QLabel* m_title = nullptr;
};

} // namespace destiny::ui
