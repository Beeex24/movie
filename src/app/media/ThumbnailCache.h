#pragma once

// Qt 6.4's moc cannot parse the C++20 standard headers pulled in by the
// engine; moc only needs type names, so it skips these includes.
#ifndef Q_MOC_RUN
#include "destiny/core/Uuid.h"
#endif

#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>

namespace destiny::ui {

/// In-memory thumbnails per asset (UI thread only). Thumbnails are a UI
/// concern, so they live here and not in the model.
class ThumbnailCache final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    void set(const Uuid& id, QImage image);
    void remove(const Uuid& id);
    void clear();
    [[nodiscard]] QImage get(const Uuid& id) const;
    [[nodiscard]] bool contains(const Uuid& id) const;

signals:
    void thumbnailChanged(const QString& assetId);

private:
    QHash<QString, QImage> m_images;
};

} // namespace destiny::ui
