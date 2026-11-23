#include "MediaImportController.h"

#include "Paths.h"
#include "ThumbnailCache.h"
#include "WaveformCache.h"

#include "destiny/media/AudioDecoder.h"

#include "destiny/media/MediaProbe.h"
#include "destiny/media/SupportedFormats.h"
#include "destiny/media/Thumbnail.h"

#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>

#include <algorithm>
#include <cstring>

namespace destiny::ui {

namespace {

QImage toQImage(const media::RgbaImage& src)
{
    QImage img(src.width, src.height, QImage::Format_RGBA8888);
    if (img.isNull()) {
        return {};
    }
    const auto rowBytes = static_cast<std::size_t>(src.width) * 4;
    for (int y = 0; y < src.height; ++y) {
        std::memcpy(img.scanLine(y), src.pixels.data() + static_cast<std::size_t>(y) * rowBytes, rowBytes);
    }
    return img;
}

struct JobResult {
    media::ProbeResult probe;
    QImage thumbnail;
    std::shared_ptr<const media::Waveform> waveform;
};

} // namespace

MediaImportController::MediaImportController(model::MediaLibrary& library, ThumbnailCache& thumbnails,
                                             WaveformCache& waveforms, QObject* parent)
    : QObject(parent), m_library(library), m_thumbnails(thumbnails), m_waveforms(waveforms)
{
    // Decoding is CPU and I/O heavy; a few parallel jobs keep the UI and the
    // disk responsive while still importing quickly.
    m_pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 4));
}

MediaImportController::~MediaImportController()
{
    m_cancel->store(true);
    m_pool.clear();
    m_pool.waitForDone();
}

MediaImportController::ImportSummary MediaImportController::importPaths(const QStringList& paths)
{
    ImportSummary summary;
    QStringList files;
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            QDirIterator it(fi.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString f = it.next();
                if (media::hasSupportedExtension(toFsPath(f))) {
                    files << f; // unsupported files inside folders are skipped silently
                }
            }
        } else if (!fi.exists()) {
            summary.notFound << fi.fileName();
        } else if (!media::hasSupportedExtension(toFsPath(p))) {
            summary.unsupported << fi.fileName();
        } else {
            files << fi.absoluteFilePath();
        }
    }

    for (const QString& f : files) {
        const auto result = m_library.add(toFsPath(f));
        if (!result.inserted) {
            ++summary.duplicates;
            continue;
        }
        const model::MediaAsset* asset = m_library.find(result.id);
        startJob(asset->id, asset->revision, asset->path);
        ++summary.queued;
    }
    return summary;
}

bool MediaImportController::relink(const model::AssetId& id, const QString& newPath)
{
    if (!m_library.relink(id, toFsPath(newPath))) {
        return false;
    }
    m_thumbnails.remove(id);
    m_waveforms.remove(id);
    const model::MediaAsset* asset = m_library.find(id);
    startJob(asset->id, asset->revision, asset->path);
    return true;
}

void MediaImportController::reprobe(const model::AssetId& id)
{
    if (const model::MediaAsset* asset = m_library.find(id)) {
        startJob(asset->id, asset->revision, asset->path);
    }
}

void MediaImportController::refreshLinkStatus()
{
    m_library.refreshLinkStatus();
}

void MediaImportController::startJob(const model::AssetId& id, std::uint64_t revision,
                                     const std::filesystem::path& path)
{
    ++m_pending;
    auto cancel = m_cancel;
    m_pool.start([this, id, revision, path, cancel] {
        // ---- worker thread: no access to the library or any QObject here ----
        auto result = std::make_shared<JobResult>();
        result->probe = media::probeMedia(path, cancel.get());
        if (result->probe.ok() && !cancel->load()) {
            const auto thumb = media::extractThumbnail(path, *result->probe.info, kThumbnailWidth,
                                                       kThumbnailHeight, cancel.get());
            if (thumb.image && !thumb.image->empty()) {
                result->thumbnail = toQImage(*thumb.image);
            }
            // A missing thumbnail is not an import failure: the asset is still usable.
            const auto& info = *result->probe.info;
            if (info.audio && info.duration && !cancel->load()) {
                auto wf = std::make_shared<media::Waveform>(
                    media::computeWaveform(path, *info.duration, kWaveformBinsPerSecond, cancel.get()));
                if (!wf->peaks.empty()) {
                    result->waveform = std::move(wf);
                }
            }
        }
        if (cancel->load()) {
            return; // controller is shutting down
        }
        // ---- back to the UI thread. If `this` is gone the call is dropped. ----
        QMetaObject::invokeMethod(
            this,
            [this, id, revision, result] {
                --m_pending;
                const QString key = fromUtf8(id.toString());
                bool applied = false;
                if (result->probe.ok()) {
                    applied = m_library.setProbeSucceeded(id, revision, std::move(*result->probe.info));
                    if (applied && !result->thumbnail.isNull()) {
                        m_thumbnails.set(id, result->thumbnail);
                    }
                    if (applied && result->waveform) {
                        m_waveforms.set(id, result->waveform);
                    }
                    emit jobFinished(key, applied, {});
                } else {
                    applied = m_library.setProbeFailed(id, revision, result->probe.error);
                    emit jobFinished(key, false, fromUtf8(result->probe.error));
                }
                if (m_pending == 0) {
                    emit allJobsFinished();
                }
            },
            Qt::QueuedConnection);
    });
}

} // namespace destiny::ui
