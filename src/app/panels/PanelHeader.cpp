#include "PanelHeader.h"

#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QToolButton>

namespace destiny::ui {

PanelHeader::PanelHeader(const QList<QAction*>& actions, QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("PanelHeader"));
    setAttribute(Qt::WA_StyledBackground, true);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(6, 3, 6, 3);
    m_layout->setSpacing(2);

    for (QAction* action : actions) {
        if (!action) {
            auto* sep = new QFrame(this);
            sep->setFrameShape(QFrame::VLine);
            sep->setFixedWidth(9);
            sep->setStyleSheet(QStringLiteral("color: palette(mid);"));
            m_layout->addWidget(sep);
            continue;
        }
        auto* button = new QToolButton(this);
        button->setDefaultAction(action);
        button->setAutoRaise(true);
        button->setIconSize(QSize(16, 16));
        m_layout->addWidget(button);
    }
    // Buttons stay left-aligned; trailing widgets go after this stretch.
    m_layout->addStretch(1);
}

void PanelHeader::addTrailingWidget(QWidget* widget)
{
    m_layout->addWidget(widget);
}

} // namespace destiny::ui
