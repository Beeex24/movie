#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "destiny/render/FramePlan.h"
#endif

#include "FrameRenderer.h"

#include <QImage>
#include <QObject>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

namespace destiny::ui {

/// What the renderer thread needs: the plan plus the files behind its assets.
/// A self-contained copy, so the thread never reads the document.
struct RenderRequest {
    render::FramePlan plan;
    std::unordered_map<Uuid, std::filesystem::path> assetPaths;
    std::uint64_t serial = 0;
};

/// Renders frame plans on a dedicated thread with a FrameRenderer.
///
/// Only the newest request matters: if several arrive while one frame is
/// being rendered, the older ones are dropped (smooth scrubbing).
class PreviewRenderer final : public QObject {
    Q_OBJECT

public:
    explicit PreviewRenderer(QObject* parent = nullptr);
    ~PreviewRenderer() override;

    void request(RenderRequest request);
    /// Effect cache size of the renderer thread (applied before its next frame).
    void setEffectCacheLimit(std::size_t bytes) { m_cacheLimit = bytes; }

signals:
    /// Emitted on the thread that owns this object (the UI thread).
    void frameRendered(const QImage& image, qint64 frame, quint64 serial, double renderMs, const LayerBoxes& boxes);

private:
    void run();
    QImage renderOnWorker(const RenderRequest& request, LayerBoxes& boxes);

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::optional<RenderRequest> m_pending;
    bool m_stop = false;

    std::unique_ptr<FrameRenderer> m_frames; ///< touched only by the renderer thread
    std::atomic<std::size_t> m_cacheLimit{FrameRenderer::kDefaultEffectCacheBytes};
};

} // namespace destiny::ui
