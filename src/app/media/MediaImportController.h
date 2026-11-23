#pragma once

// Qt 6.4's moc cannot parse the C++20 standard headers pulled in by the
// engine; moc only needs type names, so it skips these includes.
#ifndef Q_MOC_RUN
#include "destiny/model/MediaLibrary.h"
#endif

#include <QObject>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <filesystem>
#include <memory>

namespace destiny::ui {

class ThumbnailCache;
class WaveformCache;

/// Imports files into the MediaLibrary without blocking the UI:
/// probing and thumbnail extraction run on a private thread pool and the
/// results are applied on the UI thread.
///
/// Shutdown is safe: the destructor cancels running FFmpeg I/O, drops queued
/// jobs and waits, so no worker outlives the library.
class MediaImportController final : public QObject {
    Q_OBJECT

public:
    struct ImportSummary {
        int queued = 0;
        int duplicates = 0;
        QStringList unsupported; ///< file names rejected by extension
        QStringList notFound;
    };

    static constexpr int kThumbnailWidth = 320;
    static constexpr int kThumbnailHeight = 180;

    static constexpr int kWaveformBinsPerSecond = 100;

    MediaImportController(model::MediaLibrary& library, ThumbnailCache& thumbnails, WaveformCache& waveforms,
                          QObject* parent = nullptr);
    ~MediaImportController() override;

    /// Files and folders (folders are scanned recursively for supported files).
    ImportSummary importPaths(const QStringList& paths);

    /// Points an asset at a different file and re-analyzes it.
    /// Returns false if the file is already used by another asset.
    bool relink(const model::AssetId& id, const QString& newPath);

    /// Analyses an asset again (after a project was opened).
    void reprobe(const model::AssetId& id);

    /// Re-checks which files are missing (e.g. when the app regains focus).
    void refreshLinkStatus();

    [[nodiscard]] int pendingJobs() const noexcept { return m_pending; }

signals:
    void jobFinished(const QString& assetId, bool ok, const QString& error);
    void allJobsFinished();

private:
    void startJob(const model::AssetId& id, std::uint64_t revision, const std::filesystem::path& path);

    model::MediaLibrary& m_library;
    ThumbnailCache& m_thumbnails;
    WaveformCache& m_waveforms;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
    int m_pending = 0;
};

} // namespace destiny::ui
