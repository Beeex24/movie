#include "ThumbnailCache.h"

#include "Paths.h"

namespace destiny::ui {

void ThumbnailCache::set(const Uuid& id, QImage image)
{
    const QString key = fromUtf8(id.toString());
    m_images.insert(key, std::move(image));
    emit thumbnailChanged(key);
}

void ThumbnailCache::remove(const Uuid& id)
{
    const QString key = fromUtf8(id.toString());
    if (m_images.remove(key) > 0) {
        emit thumbnailChanged(key);
    }
}

void ThumbnailCache::clear()
{
    const auto keys = m_images.keys();
    m_images.clear();
    for (const auto& k : keys) {
        emit thumbnailChanged(k);
    }
}

QImage ThumbnailCache::get(const Uuid& id) const
{
    return m_images.value(fromUtf8(id.toString()));
}

bool ThumbnailCache::contains(const Uuid& id) const
{
    return m_images.contains(fromUtf8(id.toString()));
}

} // namespace destiny::ui
