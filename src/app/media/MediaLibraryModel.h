#pragma once

// Qt 6.4's moc cannot parse the C++20 standard headers pulled in by the
// engine; moc only needs type names, so it skips these includes.
#ifndef Q_MOC_RUN
#include "destiny/model/MediaLibrary.h"
#endif

#include <QAbstractListModel>
#include <QStringList>

class QMimeData;

namespace destiny::ui {

class ThumbnailCache;

/// Qt item-model adapter over model::MediaLibrary (which stays Qt-free).
class MediaLibraryModel final : public QAbstractListModel, private model::MediaLibraryObserver {
    Q_OBJECT

public:
    enum Role {
        AssetIdRole = Qt::UserRole + 1, ///< QString (uuid)
        StatusRole,                     ///< int (model::AssetStatus)
        KindRole,                       ///< int (MediaKind) or -1 while unknown
        DurationTextRole,               ///< QString, empty for stills
        SummaryRole,                    ///< QString
        ThumbnailRole,                  ///< QImage (may be null)
        ErrorRole,                      ///< QString
    };

    /// MIME type carrying newline-separated asset ids when dragging out of the
    /// media panel (the timeline accepts it from Phase 3).
    static inline const QString kAssetIdsMimeType = QStringLiteral("application/x-destiny-asset-ids");

    MediaLibraryModel(model::MediaLibrary& library, ThumbnailCache& thumbnails, QObject* parent = nullptr);
    ~MediaLibraryModel() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    [[nodiscard]] Qt::DropActions supportedDragActions() const override;

    [[nodiscard]] const model::MediaAsset* assetAt(const QModelIndex& index) const;
    [[nodiscard]] QModelIndex indexOf(const model::AssetId& id) const;

private:
    void assetAboutToBeAdded(std::size_t index) override;
    void assetAdded(const model::AssetId& id, std::size_t index) override;
    void assetChanged(const model::AssetId& id, std::size_t index) override;
    void assetAboutToBeRemoved(const model::AssetId& id, std::size_t index) override;
    void assetRemoved(const model::AssetId& id) override;
    void libraryAboutToReset() override;
    void libraryReset() override;
    void onThumbnailChanged(const QString& assetId);

    model::MediaLibrary& m_library;
    ThumbnailCache& m_thumbnails;
};

} // namespace destiny::ui
