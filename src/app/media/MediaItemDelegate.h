#pragma once

#include <QStyledItemDelegate>

namespace destiny::ui {

/// Paints a media asset as a card: 16:9 thumbnail well (thumbnail, kind
/// icon or status), duration badge, name and one summary line.
class MediaItemDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    static constexpr int kCardWidth = 156;
    static constexpr int kPadding = 6;

    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

} // namespace destiny::ui
