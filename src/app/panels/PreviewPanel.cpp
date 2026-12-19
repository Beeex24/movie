#include "PreviewPanel.h"

#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "playback/PlaybackController.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "theme/Icons.h"
#include "timeline/TimelineController.h"

#include "destiny/core/Timecode.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace destiny::ui {

PreviewPanel::PreviewPanel(ActionManager& actions, AppSession& session, QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("PanelBody"));
    setAttribute(Qt::WA_StyledBackground, true);

    m_presenter = new PreviewPresenter(session, this);
    m_view = createPreviewView(this);
    m_view->setCanvasSize(m_presenter->canvasSize());
    m_interaction = new PreviewInteraction(session, *m_presenter, *m_view); // owned by the view widget
    connect(m_presenter, &PreviewPresenter::frameShown, this, [this](const QImage& image) { m_view->setFrame(image); });
    connect(&session, &AppSession::settingsChanged, this, [this] { m_view->setCanvasSize(m_presenter->canvasSize()); });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_view->widget(), 1);

    auto* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("TransportBar"));
    bar->setAttribute(Qt::WA_StyledBackground, true);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(10, 4, 10, 8);
    row->setSpacing(4);

    auto* timecode = new QLabel(bar);
    timecode->setObjectName(QStringLiteral("TimecodeLabel"));
    timecode->setToolTip(tr("現在位置（時:分:秒:フレーム）"));
    auto updateTimecode = [timecode, &session] {
        const auto t = frameToTime(session.timelineController().playhead(), session.frameRate());
        timecode->setText(QString::fromStdString(t ? formatTimecode(*t, session.frameRate()) : std::string()));
    };
    updateTimecode();
    connect(&session.timelineController(), &TimelineController::playheadChanged, timecode, updateTimecode);
    connect(&session, &AppSession::settingsChanged, timecode, updateTimecode);
    row->addWidget(timecode);
    row->addSpacing(10);

    // 3D tools: camera operation mode and the gizmo of extended objects.
    auto* cameraMode = new QToolButton(bar);
    cameraMode->setObjectName(QStringLiteral("preview.cameraMode"));
    cameraMode->setIcon(makeIcon(IconId::Camera));
    cameraMode->setText(tr("カメラ操作"));
    cameraMode->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    cameraMode->setCheckable(true);
    cameraMode->setAutoRaise(true);
    cameraMode->setToolTip(tr("カメラ操作モード：プレビューのドラッグでカメラを回し（注視点があればその周りを回る）、"
                              "Shift+ドラッグで移動、ホイールでズーム、Ctrl+ホイールで前後に移動。Esc で終了"));
    connect(cameraMode, &QToolButton::toggled, m_interaction, &PreviewInteraction::setCameraMode);
    connect(m_interaction, &PreviewInteraction::cameraModeChanged, cameraMode, &QToolButton::setChecked);
    auto* cameraReset = new QToolButton(bar);
    cameraReset->setObjectName(QStringLiteral("preview.cameraReset"));
    cameraReset->setIcon(makeIcon(IconId::Reset));
    cameraReset->setAutoRaise(true);
    cameraReset->setToolTip(tr("カメラを初期位置に戻す（再生位置のカメラ。対象レイヤー数はそのまま）"));
    connect(cameraReset, &QToolButton::clicked, m_interaction, [this] { m_interaction->resetCamera(); });
    auto* gizmo = new QToolButton(bar);
    gizmo->setObjectName(QStringLiteral("preview.gizmo"));
    gizmo->setText(tr("Gizmo"));
    gizmo->setCheckable(true);
    gizmo->setChecked(m_interaction->gizmoVisible());
    gizmo->setAutoRaise(true);
    gizmo->setToolTip(tr("選択中の拡張描画（3D）のオブジェクトに、X・Y・Z の操作つまみを表示する"));
    connect(gizmo, &QToolButton::toggled, m_interaction, &PreviewInteraction::setGizmoVisible);
    auto* gizmoMode = new QComboBox(bar);
    gizmoMode->setObjectName(QStringLiteral("preview.gizmoMode"));
    gizmoMode->addItem(tr("移動"), static_cast<int>(GizmoMode::Move));
    gizmoMode->addItem(tr("回転"), static_cast<int>(GizmoMode::Rotate));
    gizmoMode->addItem(tr("拡縮"), static_cast<int>(GizmoMode::Scale));
    gizmoMode->setToolTip(tr("Gizmo の種類（Shift：拡縮は X・Y・Z を同時に、回転は 15° ずつ）"));
    connect(gizmoMode, &QComboBox::currentIndexChanged, m_interaction, [this, gizmoMode] {
        m_interaction->setGizmoMode(static_cast<GizmoMode>(gizmoMode->currentData().toInt()));
    });
    connect(gizmo, &QToolButton::toggled, gizmoMode, &QComboBox::setEnabled);
    for (QWidget* w : {static_cast<QWidget*>(cameraMode), static_cast<QWidget*>(cameraReset),
                       static_cast<QWidget*>(gizmo), static_cast<QWidget*>(gizmoMode)}) {
        row->addWidget(w);
    }
    row->addStretch(1);

    using namespace action_ids;
    for (const QString& id : {PlaybackPrevFrame, PlaybackPlayPause, PlaybackNextFrame, PlaybackStop}) {
        auto* button = new QToolButton(bar);
        button->setDefaultAction(actions.get(id));
        button->setAutoRaise(true);
        button->setIconSize(id == PlaybackPlayPause ? QSize(22, 22) : QSize(18, 18));
        row->addWidget(button);
    }
    row->addStretch(1);

    // Render time while paused, displayed frames per second while playing.
    m_stats = new QLabel(bar);
    m_stats->setProperty("role", QStringLiteral("muted"));
    m_stats->setMinimumWidth(84);
    m_stats->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_stats->setToolTip(tr("プレビューの描画時間 / 再生中の表示フレームレート"));
    row->addWidget(m_stats);
    auto* fpsClock = new QElapsedTimer;
    auto* fpsFrames = new int(0);
    connect(this, &QObject::destroyed, this, [fpsClock, fpsFrames] {
        delete fpsClock;
        delete fpsFrames;
    });
    connect(m_presenter, &PreviewPresenter::renderTimeChanged, this, [this, &session, fpsClock, fpsFrames](double ms) {
        if (!session.playback().isPlaying()) {
            m_stats->setText(tr("%1 ms").arg(ms, 0, 'f', 1));
            return;
        }
        if (!fpsClock->isValid()) {
            fpsClock->start();
            *fpsFrames = 0;
        }
        ++*fpsFrames;
        if (fpsClock->elapsed() >= 500) {
            m_stats->setText(tr("%1 fps").arg(*fpsFrames * 1000.0 / static_cast<double>(fpsClock->elapsed()), 0, 'f', 1));
            fpsClock->restart();
            *fpsFrames = 0;
        }
    });
    connect(&session.playback(), &PlaybackController::playingChanged, this, [fpsClock](bool) { fpsClock->invalidate(); });

    m_quality = new QComboBox(bar);
    m_quality->addItem(tr("フル"), 1);
    m_quality->addItem(tr("1/2"), 2);
    m_quality->addItem(tr("1/4"), 4);
    m_quality->setCurrentIndex(1);
    m_quality->setToolTip(tr("プレビュー解像度（下げると再生が軽くなります。書き出しには影響しません）"));
    connect(m_quality, &QComboBox::currentIndexChanged, this, [this] {
        m_presenter->setScaleDivisor(m_quality->currentData().toInt());
        m_view->setCanvasSize(m_presenter->canvasSize());
    });
    row->addWidget(m_quality);

    layout->addWidget(bar);
}

PreviewPanel::~PreviewPanel() = default;

} // namespace destiny::ui
