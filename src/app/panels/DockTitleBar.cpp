#include "DockTitleBar.h"

#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <algorithm>

namespace destiny::ui {

namespace {

QToolButton* makeButton(IconId icon, const QString& tip, QWidget* parent)
{
    auto* b = new QToolButton(parent);
    b->setIcon(makeIcon(icon));
    b->setIconSize(QSize(12, 12));
    b->setAutoRaise(true);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

} // namespace

DockTitleBar::DockTitleBar(QDockWidget* dock, IconId icon) : QWidget(dock)
{
    setObjectName(QStringLiteral("DockTitleBar"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 2, 4, 2);
    layout->setSpacing(6);

    auto* iconLabel = new QLabel(this);
    iconLabel->setPixmap(makeIcon(icon).pixmap(QSize(14, 14), devicePixelRatioF(), QIcon::Disabled));
    layout->addWidget(iconLabel);

    m_title = new QLabel(dock->windowTitle(), this);
    layout->addWidget(m_title, 1);
    connect(dock, &QDockWidget::windowTitleChanged, m_title, &QLabel::setText);

    auto* floatButton = makeButton(IconId::Float, tr("ウィンドウとして切り離す / 戻す"), this);
    connect(floatButton, &QToolButton::clicked, dock, [dock] { dock->setFloating(!dock->isFloating()); });
    layout->addWidget(floatButton);

    auto* closeButton = makeButton(IconId::Close, tr("パネルを閉じる（表示メニューから再表示できます）"), this);
    connect(closeButton, &QToolButton::clicked, dock, &QDockWidget::close);
    layout->addWidget(closeButton);
}

QSize DockTitleBar::sizeHint() const
{
    QSize s = QWidget::sizeHint();
    s.setHeight(std::max(s.height(), 26));
    return s;
}

QSize DockTitleBar::minimumSizeHint() const
{
    return {60, sizeHint().height()};
}

} // namespace destiny::ui
