#pragma once

#include "destiny/core/MediaInfo.h"
#include "destiny/core/Uuid.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace destiny::model {

using AssetId = Uuid;

enum class AssetStatus {
    Analyzing, ///< added, probe in progress
    Ready,     ///< probed successfully, file present
    Error,     ///< file exists but could not be read
    Missing,   ///< file no longer at its path (link broken) — can be relinked
};

struct MediaAsset {
    AssetId id;
    std::filesystem::path path;
    AssetStatus status = AssetStatus::Analyzing;
    std::optional<MediaInfo> info; ///< kept while Missing, so the project stays consistent
    std::string error;
    /// Bumped whenever the asset's file changes (add / relink). Results of an
    /// asynchronous probe carry the revision they were started for, so a
    /// late result for an old path can never overwrite newer state.
    std::uint64_t revision = 0;

    [[nodiscard]] std::string displayName() const;
};

/// Receives change notifications. All calls happen on the thread that
/// modifies the library (the UI thread in the application).
class MediaLibraryObserver {
public:
    virtual ~MediaLibraryObserver() = default;
    virtual void assetAboutToBeAdded(std::size_t index) = 0;
    virtual void assetAdded(const AssetId& id, std::size_t index) = 0;
    virtual void assetChanged(const AssetId& id, std::size_t index) = 0;
    virtual void assetAboutToBeRemoved(const AssetId& id, std::size_t index) = 0;
    virtual void assetRemoved(const AssetId& id) = 0;
    /// The whole list is replaced (new / open project).
    virtual void libraryAboutToReset() = 0;
    virtual void libraryReset() = 0;
};

/// The project's list of imported media files ("素材"). Not thread-safe:
/// owned and mutated by one thread; workers only compute results that are
/// then applied here.
class MediaLibrary {
public:
    struct AddResult {
        AssetId id;
        bool inserted = false; ///< false: the file was already in the library
    };

    MediaLibrary() = default;
    MediaLibrary(const MediaLibrary&) = delete;
    MediaLibrary& operator=(const MediaLibrary&) = delete;

    /// Adds a file in Analyzing state. The same file (see samePath) is never
    /// added twice; the existing id is returned instead.
    AddResult add(const std::filesystem::path& path);

    /// Applies a probe result. Ignored (returns false) if the asset no longer
    /// exists or `revision` is stale.
    bool setProbeSucceeded(const AssetId& id, std::uint64_t revision, MediaInfo info);
    bool setProbeFailed(const AssetId& id, std::uint64_t revision, std::string error);

    bool remove(const AssetId& id);

    /// Replaces all assets (loading a project). Revisions are renumbered so
    /// results of probes started before the reset are ignored.
    void restore(std::vector<MediaAsset> assets);

    /// Points an asset at a new file (e.g. after it was moved). The asset keeps
    /// its id, so everything that references it stays valid. Status becomes
    /// Analyzing and the revision is bumped; the caller re-probes.
    /// Fails if newPath is already used by another asset.
    bool relink(const AssetId& id, const std::filesystem::path& newPath);

    /// Checks every asset's file on disk: Ready/Error -> Missing when the file
    /// is gone; Missing -> Ready when it is back and was probed before.
    /// Returns the ids whose status changed.
    std::vector<AssetId> refreshLinkStatus();

    [[nodiscard]] const MediaAsset* find(const AssetId& id) const;
    [[nodiscard]] std::optional<std::size_t> indexOf(const AssetId& id) const;
    [[nodiscard]] std::optional<AssetId> findByPath(const std::filesystem::path& path) const;
    [[nodiscard]] const std::vector<MediaAsset>& assets() const noexcept { return m_assets; }
    [[nodiscard]] std::size_t size() const noexcept { return m_assets.size(); }

    void addObserver(MediaLibraryObserver* observer);
    void removeObserver(MediaLibraryObserver* observer);

private:
    MediaAsset* findMutable(const AssetId& id);
    void notifyChanged(const AssetId& id);

    std::vector<MediaAsset> m_assets;
    std::vector<MediaLibraryObserver*> m_observers;
    std::uint64_t m_nextRevision = 1;
};

[[nodiscard]] const char* toString(AssetStatus status) noexcept;

} // namespace destiny::model
