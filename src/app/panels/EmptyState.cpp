#include "EmptyState.h"

#include "theme/Theme.h"

#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QVBoxLayout>

namespace destiny::ui {

namespace {

/// Draws the icon in the muted colour at the widget's device pixel ratio.
class IconLabel final : public QWidget {
public:
    IconLabel(IconId icon, int size, QWidget* parent) : QWidget(parent), m_icon(icon)
    {
        setFixedSize(size, size);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        paintIcon(p, m_icon, rect(), darkColors().textDisabled);
    }

private:
    IconId m_icon;
};

QLabel* makeLabel(const QString& text, const char* role, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setProperty("role", QString::fromLatin1(role));
    label->setAlignment(Qt::AlignHCenter);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

} // namespace

EmptyState::EmptyState(IconId icon, const QString& title, const QString& description,
                       const QString& plannedPhase, QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 16, 24, 16);
    layout->setSpacing(6);
    layout->addStretch(1);
    layout->addWidget(new IconLabel(icon, 36, this), 0, Qt::AlignHCenter);
    layout->addSpacing(4);
    layout->addWidget(makeLabel(title, "emptyTitle", this));
    // No alignment flag here: a word-wrapped QLabel only gets its
    // height-for-width when it spans the layout's full width.
    layout->addWidget(makeLabel(description, "muted", this));
    if (!plannedPhase.isEmpty()) {
        layout->addSpacing(4);
        auto* tag = makeLabel(tr("未実装・%1で対応予定").arg(plannedPhase), "phaseTag", this);
        tag->setWordWrap(false);
        layout->addWidget(tag, 0, Qt::AlignHCenter);
    }
    layout->addStretch(1);
}

} // namespace destiny::ui
