#include "destiny/model/MediaLibrary.h"

#include "destiny/model/PathUtil.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace destiny::model {

std::string MediaAsset::displayName() const
{
    const std::u8string name = path.filename().u8string();
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

MediaLibrary::AddResult MediaLibrary::add(const std::filesystem::path& path)
{
    if (auto existing = findByPath(path)) {
        return {*existing, false};
    }
    MediaAsset asset;
    asset.id = AssetId::generate();
    asset.path = path;
    asset.status = AssetStatus::Analyzing;
    asset.revision = m_nextRevision++;
    for (auto* o : m_observers) {
        o->assetAboutToBeAdded(m_assets.size());
    }
    m_assets.push_back(std::move(asset));

    const AssetId id = m_assets.back().id;
    const std::size_t index = m_assets.size() - 1;
    for (auto* o : m_observers) {
        o->assetAdded(id, index);
    }
    return {id, true};
}

bool MediaLibrary::setProbeSucceeded(const AssetId& id, std::uint64_t revision, MediaInfo info)
{
    MediaAsset* asset = findMutable(id);
    if (!asset || asset->revision != revision) {
        return false;
    }
    asset->info = std::move(info);
    asset->error.clear();
    asset->status = AssetStatus::Ready;
    notifyChanged(id);
    return true;
}

bool MediaLibrary::setProbeFailed(const AssetId& id, std::uint64_t revision, std::string error)
{
    MediaAsset* asset = findMutable(id);
    if (!asset || asset->revision != revision) {
        return false;
    }
    std::error_code ec;
    asset->status = std::filesystem::exists(asset->path, ec) ? AssetStatus::Error : AssetStatus::Missing;
    asset->error = std::move(error);
    notifyChanged(id);
    return true;
}

bool MediaLibrary::remove(const AssetId& id)
{
    const auto index = indexOf(id);
    if (!index) {
        return false;
    }
    for (auto* o : m_observers) {
        o->assetAboutToBeRemoved(id, *index);
    }
    m_assets.erase(m_assets.begin() + static_cast<std::ptrdiff_t>(*index));
    for (auto* o : m_observers) {
        o->assetRemoved(id);
    }
    return true;
}

void MediaLibrary::restore(std::vector<MediaAsset> assets)
{
    for (auto* o : m_observers) {
        o->libraryAboutToReset();
    }
    m_assets = std::move(assets);
    for (auto& a : m_assets) {
        a.revision = m_nextRevision++;
    }
    for (auto* o : m_observers) {
        o->libraryReset();
    }
}

bool MediaLibrary::relink(const AssetId& id, const std::filesystem::path& newPath)
{
    MediaAsset* asset = findMutable(id);
    if (!asset) {
        return false;
    }
    if (auto other = findByPath(newPath); other && *other != id) {
        return false;
    }
    asset->path = newPath;
    asset->status = AssetStatus::Analyzing;
    asset->error.clear();
    asset->revision = m_nextRevision++;
    notifyChanged(id);
    return true;
}

std::vector<AssetId> MediaLibrary::refreshLinkStatus()
{
    std::vector<AssetId> changed;
    for (auto& asset : m_assets) {
        if (asset.status == AssetStatus::Analyzing) {
            continue;
        }
        std::error_code ec;
        const bool exists = std::filesystem::is_regular_file(asset.path, ec);
        AssetStatus next = asset.status;
        if (!exists) {
            next = AssetStatus::Missing;
        } else if (asset.status == AssetStatus::Missing) {
            next = asset.info ? AssetStatus::Ready : AssetStatus::Error;
        }
        if (next != asset.status) {
            asset.status = next;
            changed.push_back(asset.id);
        }
    }
    for (const auto& id : changed) {
        notifyChanged(id);
    }
    return changed;
}

const MediaAsset* MediaLibrary::find(const AssetId& id) const
{
    const auto it = std::find_if(m_assets.begin(), m_assets.end(), [&](const MediaAsset& a) { return a.id == id; });
    return it == m_assets.end() ? nullptr : &*it;
}

MediaAsset* MediaLibrary::findMutable(const AssetId& id)
{
    return const_cast<MediaAsset*>(std::as_const(*this).find(id));
}

std::optional<std::size_t> MediaLibrary::indexOf(const AssetId& id) const
{
    for (std::size_t i = 0; i < m_assets.size(); ++i) {
        if (m_assets[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<AssetId> MediaLibrary::findByPath(const std::filesystem::path& path) const
{
    const auto key = pathKey(path);
    for (const auto& a : m_assets) {
        if (pathKey(a.path) == key) {
            return a.id;
        }
    }
    return std::nullopt;
}

void MediaLibrary::addObserver(MediaLibraryObserver* observer)
{
    if (observer && std::find(m_observers.begin(), m_observers.end(), observer) == m_observers.end()) {
        m_observers.push_back(observer);
    }
}

void MediaLibrary::removeObserver(MediaLibraryObserver* observer)
{
    m_observers.erase(std::remove(m_observers.begin(), m_observers.end(), observer), m_observers.end());
}

void MediaLibrary::notifyChanged(const AssetId& id)
{
    const auto index = indexOf(id);
    if (!index) {
        return;
    }
    for (auto* o : m_observers) {
        o->assetChanged(id, *index);
    }
}

const char* toString(AssetStatus status) noexcept
{
    switch (status) {
    case AssetStatus::Analyzing: return "analyzing";
    case AssetStatus::Ready: return "ready";
    case AssetStatus::Error: return "error";
    case AssetStatus::Missing: return "missing";
    }
    return "unknown";
}

} // namespace destiny::model
