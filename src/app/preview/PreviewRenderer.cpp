#include "PreviewRenderer.h"


#include <QElapsedTimer>
#include <QMetaObject>

#include <cstdio>

#include <cstring>
#include <map>

namespace destiny::ui {

PreviewRenderer::PreviewRenderer(QObject* parent) : QObject(parent), m_frames(std::make_unique<FrameRenderer>())
{
    m_thread = std::thread([this] { run(); });
}

PreviewRenderer::~PreviewRenderer()
{
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
        m_pending.reset();
    }
    m_wake.notify_all();
    m_thread.join();
}

void PreviewRenderer::request(RenderRequest request)
{
    {
        const std::lock_guard lock(m_mutex);
        m_pending = std::move(request); // replaces any older, not yet started request
    }
    m_wake.notify_one();
}

void PreviewRenderer::run()
{
    while (true) {
        RenderRequest req;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || m_pending.has_value(); });
            if (m_stop) {
                return;
            }
            req = std::move(*m_pending);
            m_pending.reset();
        }
        QElapsedTimer timer;
        timer.start();
        LayerBoxes boxes;
        QImage image = renderOnWorker(req, boxes);
        const double ms = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        const qint64 frame = req.plan.frame;
        const quint64 serial = req.serial;
        {
            const std::lock_guard lock(m_mutex);
            if (m_stop) {
                return;
            }
        }
        // Delivered on the UI thread; dropped automatically if this object is gone.
        QMetaObject::invokeMethod(
            this,
            [this, image, frame, serial, ms, boxes = std::move(boxes)] {
                emit frameRendered(image, frame, serial, ms, boxes);
            },
            Qt::QueuedConnection);
    }
}

QImage PreviewRenderer::renderOnWorker(const RenderRequest& req, LayerBoxes& boxes)
{
    m_frames->setEffectCacheLimit(m_cacheLimit.load());
    const RgbaImage canvas = m_frames->render(req.plan, req.assetPaths, &boxes);
    QImage image(canvas.width, canvas.height, QImage::Format_RGBA8888);
    const auto rowBytes = static_cast<std::size_t>(canvas.width) * 4;
    for (int y = 0; y < canvas.height; ++y) {
        std::memcpy(image.scanLine(y), canvas.pixel(0, y), rowBytes);
    }
    return image;
}

} // namespace destiny::ui
