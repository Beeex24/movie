#include "PreviewPresenter.h"

#include "playback/PlaybackController.h"

#include "AppSession.h"
#include "PreviewRenderer.h"
#include "media/MediaLibraryModel.h"
#include "timeline/TimelineController.h"

#include <QTimer>

#include <algorithm>
#include <functional>

namespace destiny::ui {

PreviewPresenter::PreviewPresenter(AppSession& session, QObject* parent)
    : QObject(parent), m_session(session), m_renderer(std::make_unique<PreviewRenderer>())
{
    connect(m_renderer.get(), &PreviewRenderer::frameRendered, this, &PreviewPresenter::onFrameRendered);

    auto refreshSlot = [this] { refresh(); };
    connect(&session.timelineController(), &TimelineController::playheadChanged, this, refreshSlot);
    connect(&session, &AppSession::timelineChanged, this, refreshSlot);
    connect(&session, &AppSession::settingsChanged, this, refreshSlot);
    // Draft quality while playing: back to full quality when playback stops.
    connect(&session.playback(), &PlaybackController::playingChanged, this, refreshSlot);
    connect(&session, &AppSession::renderSettingsChanged, this, [this] {
        m_renderer->setEffectCacheLimit(m_session.renderSettings().effectCacheBytes);
        refresh();
    });
    m_renderer->setEffectCacheLimit(session.renderSettings().effectCacheBytes);
    // Asset analysed / relinked / missing -> the picture may change.
    auto& model = session.libraryModel();
    connect(&model, &QAbstractItemModel::dataChanged, this, refreshSlot);
    connect(&model, &QAbstractItemModel::modelReset, this, refreshSlot);
    refresh();
}

PreviewPresenter::~PreviewPresenter() = default;

void PreviewPresenter::setScaleDivisor(int divisor)
{
    divisor = divisor == 4 ? 4 : (divisor == 1 ? 1 : 2);
    if (divisor != m_divisor) {
        m_divisor = divisor;
        refresh();
    }
}

QSize PreviewPresenter::canvasSize() const
{
    const auto& st = m_session.project().settings;
    // Even sizes keep chroma-subsampled scaling clean.
    const int w = std::max(2, (st.width / m_divisor) & ~1);
    const int h = std::max(2, (st.height / m_divisor) & ~1);
    return {w, h};
}

void PreviewPresenter::refresh()
{
    if (m_scheduled) {
        return;
    }
    m_scheduled = true;
    // Coalesce bursts (e.g. undo emits several signals) into one request.
    QTimer::singleShot(0, this, [this] {
        m_scheduled = false;
        sendRequest();
    });
}

void PreviewPresenter::sendRequest()
{
    const QSize size = canvasSize();
    RenderRequest req;
    req.plan = render::buildFramePlan(m_session.project(), m_session.timelineController().playhead(), size.width(),
                                      size.height());
    using Quality = AppSession::RenderSettings::Quality;
    const Quality q = m_session.renderSettings().previewQuality;
    render::setDraft(req.plan, q == Quality::Draft || (q == Quality::DraftWhilePlaying && m_session.playback().isPlaying()));
    std::size_t pathsHash = 0;
    for (const auto& layer : req.plan.layers) {
        if (layer.kind != render::LayerKind::Picture || !layer.asset) {
            continue;
        }
        if (const auto* asset = m_session.library().find(*layer.asset)) {
            req.assetPaths[asset->id] = asset->path;
            pathsHash ^= std::hash<std::wstring>{}(asset->path.wstring()) + 0x9e3779b9 + (pathsHash << 6);
        }
    }
    if (m_lastPlan && *m_lastPlan == req.plan && pathsHash == m_lastPathsHash) {
        return; // nothing visible changed
    }
    m_lastPlan = req.plan;
    m_lastPathsHash = pathsHash;
    req.serial = ++m_serial;
    m_renderer->request(std::move(req));
}

double PreviewPresenter::canvasScale() const
{
    const int w = m_session.project().settings.width;
    return w > 0 ? static_cast<double>(canvasSize().width()) / w : 1.0;
}

void PreviewPresenter::onFrameRendered(const QImage& image, qint64 frame, quint64 serial, double ms,
                                       const LayerBoxes& boxes)
{
    if (serial < m_shownSerial) {
        return; // an older result arriving late
    }
    m_shownSerial = serial;
    m_image = image;
    m_imageFrame = frame;
    m_boxes = boxes;
    emit frameShown(m_image, frame);
    emit renderTimeChanged(ms);
}

} // namespace destiny::ui
