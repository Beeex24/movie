#include "MediaLibraryModel.h"

#include "MediaFormatting.h"
#include "Paths.h"
#include "ThumbnailCache.h"

#include <QMimeData>
#include <QUrl>

namespace destiny::ui {

MediaLibraryModel::MediaLibraryModel(model::MediaLibrary& library, ThumbnailCache& thumbnails, QObject* parent)
    : QAbstractListModel(parent), m_library(library), m_thumbnails(thumbnails)
{
    m_library.addObserver(this);
    connect(&m_thumbnails, &ThumbnailCache::thumbnailChanged, this, &MediaLibraryModel::onThumbnailChanged);
}

MediaLibraryModel::~MediaLibraryModel()
{
    m_library.removeObserver(this);
}

int MediaLibraryModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_library.size());
}

const model::MediaAsset* MediaLibraryModel::assetAt(const QModelIndex& index) const
{
    if (!index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= m_library.size()) {
        return nullptr;
    }
    return &m_library.assets()[static_cast<std::size_t>(index.row())];
}

QModelIndex MediaLibraryModel::indexOf(const model::AssetId& id) const
{
    const auto i = m_library.indexOf(id);
    return i ? index(static_cast<int>(*i)) : QModelIndex();
}

QVariant MediaLibraryModel::data(const QModelIndex& index, int role) const
{
    const model::MediaAsset* asset = assetAt(index);
    if (!asset) {
        return {};
    }
    switch (role) {
    case Qt::DisplayRole: return fromUtf8(asset->displayName());
    case Qt::ToolTipRole: return formatDetails(*asset);
    case AssetIdRole: return fromUtf8(asset->id.toString());
    case StatusRole: return static_cast<int>(asset->status);
    case KindRole: return asset->info ? static_cast<int>(asset->info->kind) : -1;
    case DurationTextRole:
        return (asset->info && asset->info->duration) ? formatDuration(*asset->info->duration) : QString();
    case SummaryRole: return asset->info ? formatSummary(*asset->info) : QString();
    case ThumbnailRole: return m_thumbnails.get(asset->id);
    case ErrorRole: return fromUtf8(asset->error);
    default: return {};
    }
}

Qt::ItemFlags MediaLibraryModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QStringList MediaLibraryModel::mimeTypes() const
{
    return {kAssetIdsMimeType, QStringLiteral("text/uri-list")};
}

QMimeData* MediaLibraryModel::mimeData(const QModelIndexList& indexes) const
{
    QStringList ids;
    QList<QUrl> urls;
    for (const QModelIndex& idx : indexes) {
        if (const auto* asset = assetAt(idx)) {
            ids << fromUtf8(asset->id.toString());
            urls << QUrl::fromLocalFile(toQString(asset->path));
        }
    }
    if (ids.isEmpty()) {
        return nullptr;
    }
    auto* mime = new QMimeData;
    mime->setData(kAssetIdsMimeType, ids.join(QLatin1Char('\n')).toUtf8());
    mime->setUrls(urls); // lets users drop assets into other apps (Explorer, etc.)
    return mime;
}

Qt::DropActions MediaLibraryModel::supportedDragActions() const
{
    return Qt::CopyAction;
}

void MediaLibraryModel::assetAboutToBeAdded(std::size_t index)
{
    const int row = static_cast<int>(index);
    beginInsertRows({}, row, row);
}

void MediaLibraryModel::assetAdded(const model::AssetId&, std::size_t)
{
    endInsertRows();
}

void MediaLibraryModel::assetChanged(const model::AssetId&, std::size_t index)
{
    const QModelIndex idx = this->index(static_cast<int>(index));
    emit dataChanged(idx, idx);
}

void MediaLibraryModel::assetAboutToBeRemoved(const model::AssetId&, std::size_t index)
{
    const int row = static_cast<int>(index);
    beginRemoveRows({}, row, row);
}

void MediaLibraryModel::assetRemoved(const model::AssetId& id)
{
    endRemoveRows();
    m_thumbnails.remove(id);
}

void MediaLibraryModel::libraryAboutToReset()
{
    beginResetModel();
}

void MediaLibraryModel::libraryReset()
{
    endResetModel();
}

void MediaLibraryModel::onThumbnailChanged(const QString& assetId)
{
    if (const auto id = Uuid::parse(assetId.toStdString())) {
        const QModelIndex idx = indexOf(*id);
        if (idx.isValid()) {
            emit dataChanged(idx, idx, {ThumbnailRole});
        }
    }
}

} // namespace destiny::ui
