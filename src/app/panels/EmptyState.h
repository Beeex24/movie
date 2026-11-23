#pragma once

#include "theme/Icons.h"

#include <QWidget>

namespace destiny::ui {

/// Centered icon + title + explanation shown by a panel that has no content.
/// The optional phase tag makes unfinished panels explicit to the user.
class EmptyState final : public QWidget {
    Q_OBJECT

public:
    EmptyState(IconId icon, const QString& title, const QString& description,
               const QString& plannedPhase = {}, QWidget* parent = nullptr);
};

} // namespace destiny::ui
