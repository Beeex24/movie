#include "TimelinePanel.h"

#include "AppSession.h"
#include "TimelineCanvas.h"
#include "TimelineController.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "panels/PanelHeader.h"
#include "theme/Icons.h"

#include <QAction>
#include <QGridLayout>
#include <QMenu>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace destiny::ui {

TimelinePanel::TimelinePanel(ActionManager& actions, AppSession& session, QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("PanelBody"));
    setAttribute(Qt::WA_StyledBackground, true);

    using namespace action_ids;
    auto* header = new PanelHeader({actions.get(EditUndo), actions.get(EditRedo), nullptr, actions.get(EditSplit),
                                    actions.get(TimelineSnap), nullptr, actions.get(TimelineZoomOut),
                                    actions.get(TimelineZoomIn)},
                                   this);

    auto* addTrack = new QToolButton(header);
    addTrack->setIcon(makeIcon(IconId::Plus));
    addTrack->setText(tr("トラック"));
    addTrack->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    addTrack->setToolTip(tr("トラックを追加"));
    addTrack->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(addTrack);
    auto& controller = session.timelineController();
    menu->addAction(tr("映像トラックを追加"), this, [&session, &controller] {
        std::size_t lastVideo = 0;
        const auto& tracks = session.timeline().tracks;
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            if (tracks[i].kind == model::TrackKind::Video) {
                lastVideo = i + 1;
            }
        }
        controller.addTrack(model::TrackKind::Video, lastVideo);
    });
    menu->addAction(tr("音声トラックを追加"), this, [&session, &controller] {
        controller.addTrack(model::TrackKind::Audio, session.timeline().tracks.size());
    });
    addTrack->setMenu(menu);
    header->addTrailingWidget(addTrack);

    m_canvas = new TimelineCanvas(session, actions, this);
    m_hbar = new QScrollBar(Qt::Horizontal, this);
    m_vbar = new QScrollBar(Qt::Vertical, this);

    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);
    grid->addWidget(m_canvas, 0, 0);
    grid->addWidget(m_vbar, 0, 1);
    grid->addWidget(m_hbar, 1, 0);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header);
    layout->addLayout(grid, 1);

    connect(m_canvas, &TimelineCanvas::viewChanged, this, &TimelinePanel::syncScrollBars);
    connect(m_hbar, &QScrollBar::valueChanged, this, [this](int v) {
        if (!m_syncing) {
            m_canvas->setScroll(v, m_canvas->geometry().scrollY);
        }
    });
    connect(m_vbar, &QScrollBar::valueChanged, this, [this](int v) {
        if (!m_syncing) {
            m_canvas->setScroll(m_canvas->geometry().scrollX, v);
        }
    });

    connect(actions.get(TimelineZoomIn), &QAction::triggered, m_canvas, [this] { m_canvas->zoomBy(1.25); });
    connect(actions.get(TimelineZoomOut), &QAction::triggered, m_canvas, [this] { m_canvas->zoomBy(0.8); });
    syncScrollBars();
}

void TimelinePanel::syncScrollBars()
{
    m_syncing = true;
    const auto& g = m_canvas->geometry();
    const int laneW = m_canvas->laneWidth();
    m_hbar->setRange(0, std::max(0, static_cast<int>(std::ceil(m_canvas->contentWidth())) - laneW / 2));
    m_hbar->setPageStep(laneW);
    m_hbar->setSingleStep(std::max(1, laneW / 20));
    m_hbar->setValue(static_cast<int>(g.scrollX));
    const int laneH = m_canvas->laneHeight();
    m_vbar->setRange(0, std::max(0, m_canvas->contentHeight() - laneH));
    m_vbar->setPageStep(laneH);
    m_vbar->setValue(g.scrollY);
    m_vbar->setVisible(m_vbar->maximum() > 0);
    m_syncing = false;
}

} // namespace destiny::ui
