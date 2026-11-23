#include "MediaItemDelegate.h"

#include "MediaLibraryModel.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include "destiny/core/MediaInfo.h"
#include "destiny/model/MediaLibrary.h"

#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

namespace destiny::ui {

namespace {

int lineHeight(const QFont& font)
{
    return QFontMetrics(font).height();
}

QRect thumbRect(const QRect& card)
{
    const int w = card.width() - 2 * MediaItemDelegate::kPadding;
    return {card.left() + MediaItemDelegate::kPadding, card.top() + MediaItemDelegate::kPadding, w, w * 9 / 16};
}

IconId kindIcon(int kind)
{
    switch (static_cast<MediaKind>(kind)) {
    case MediaKind::Audio: return IconId::Audio;
    case MediaKind::Image: return IconId::Image;
    case MediaKind::Video: return IconId::Media;
    }
    return IconId::Media;
}

void drawCentredIconAndText(QPainter& p, const QRect& area, IconId icon, const QColor& color,
                            const QString& text)
{
    const int iconSize = 24;
    const QFontMetrics fm(p.font());
    const int total = iconSize + (text.isEmpty() ? 0 : 4 + fm.height());
    const int top = area.center().y() - total / 2;
    paintIcon(p, icon, QRectF(area.center().x() - iconSize / 2.0, top, iconSize, iconSize), color);
    if (!text.isEmpty()) {
        p.setPen(color);
        p.drawText(QRect(area.left(), top + iconSize + 4, area.width(), fm.height()), Qt::AlignCenter,
                   fm.elidedText(text, Qt::ElideRight, area.width() - 8));
    }
}

} // namespace

QSize MediaItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const
{
    const int thumbH = (kCardWidth - 2 * kPadding) * 9 / 16;
    QFont small = option.font;
    small.setPointSizeF(small.pointSizeF() * 0.9);
    return {kCardWidth, kPadding + thumbH + 6 + lineHeight(option.font) + 2 + lineHeight(small) + kPadding};
}

void MediaItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const auto& c = darkColors();
    QPainter& p = *painter;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect card = option.rect.adjusted(2, 2, -2, -2);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);

    // Card background / selection.
    if (selected || hovered) {
        QPainterPath bg;
        bg.addRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        p.fillPath(bg, selected ? c.accentSoft : c.hover);
        if (selected) {
            p.setPen(QPen(c.accent, 1));
            p.drawPath(bg);
        }
    }

    // Thumbnail well.
    const QRect well = thumbRect(card);
    QPainterPath wellPath;
    wellPath.addRoundedRect(QRectF(well), 4, 4);
    p.fillPath(wellPath, c.sunken);

    const auto status = static_cast<model::AssetStatus>(index.data(MediaLibraryModel::StatusRole).toInt());
    const int kind = index.data(MediaLibraryModel::KindRole).toInt();
    const QImage thumb = index.data(MediaLibraryModel::ThumbnailRole).value<QImage>();

    p.save();
    p.setClipPath(wellPath);
    if (!thumb.isNull()) {
        QSize s = thumb.size();
        s.scale(well.size(), Qt::KeepAspectRatio);
        const QRect target(well.center().x() - s.width() / 2 + 1, well.center().y() - s.height() / 2 + 1, s.width(),
                           s.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(target, thumb);
    } else if (status == model::AssetStatus::Analyzing) {
        drawCentredIconAndText(p, well, IconId::Media, c.textDisabled, tr("解析中…"));
    } else if (kind >= 0) {
        drawCentredIconAndText(p, well, kindIcon(kind), c.textMuted, {});
    }

    // Problem overlays take precedence over the thumbnail.
    if (status == model::AssetStatus::Missing || status == model::AssetStatus::Error) {
        if (!thumb.isNull()) {
            p.fillRect(well, QColor(0, 0, 0, 160));
        }
        const bool missing = status == model::AssetStatus::Missing;
        drawCentredIconAndText(p, well, IconId::Warning, missing ? c.warning : c.danger,
                               missing ? tr("リンク切れ") : tr("読み込めません"));
    }

    // Duration badge.
    const QString duration = index.data(MediaLibraryModel::DurationTextRole).toString();
    if (!duration.isEmpty() && status == model::AssetStatus::Ready) {
        QFont badgeFont = option.font;
        badgeFont.setPointSizeF(badgeFont.pointSizeF() * 0.85);
        p.setFont(badgeFont);
        const QFontMetrics fm(badgeFont);
        const QRect textRect = fm.boundingRect(duration);
        const QRect badge(well.right() - textRect.width() - 10, well.bottom() - fm.height() - 5, textRect.width() + 8,
                          fm.height() + 2);
        QPainterPath bp;
        bp.addRoundedRect(QRectF(badge), 3, 3);
        p.fillPath(bp, QColor(0, 0, 0, 190));
        p.setPen(QColor(235, 235, 235));
        p.drawText(badge, Qt::AlignCenter, duration);
    }
    p.restore();

    // Name + summary.
    const int textLeft = card.left() + kPadding;
    const int textWidth = card.width() - 2 * kPadding;
    int y = well.bottom() + 6;
    p.setFont(option.font);
    p.setPen(c.text);
    const QFontMetrics nameFm(option.font);
    p.drawText(QRect(textLeft, y, textWidth, nameFm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               nameFm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, textWidth));
    y += nameFm.height() + 2;

    QFont small = option.font;
    small.setPointSizeF(small.pointSizeF() * 0.9);
    p.setFont(small);
    p.setPen(c.textMuted);
    const QFontMetrics smallFm(small);
    QString summary = index.data(MediaLibraryModel::SummaryRole).toString();
    if (status == model::AssetStatus::Error) {
        p.setPen(c.danger);
        summary = index.data(MediaLibraryModel::ErrorRole).toString();
    }
    p.drawText(QRect(textLeft, y, textWidth, smallFm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               smallFm.elidedText(summary, Qt::ElideRight, textWidth));

    p.restore();
}

} // namespace destiny::ui
