#include "tracking/MotionTrackingDialog.h"

#include "AppSession.h"
#include "properties/LinkProperties.h"
#include "timeline/TimelineController.h"
#include "tracking/MotionTrackingJob.h"
#include "tracking/TrackView.h"

#include "destiny/media/VideoDecoder.h"
#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/MotionTracker.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace destiny::ui {

using namespace destiny::model;

namespace {

QSpinBox* spinBox(QWidget* parent, const char* name, int min, int max, int value, const QString& suffix)
{
    auto* s = new QSpinBox(parent);
    s->setObjectName(QString::fromLatin1(name));
    s->setRange(min, max);
    s->setValue(value);
    s->setSuffix(suffix);
    s->setAlignment(Qt::AlignRight);
    return s;
}

} // namespace

MotionTrackingDialog::MotionTrackingDialog(AppSession& session, ClipId clip, QWidget* parent)
    : QDialog(parent), m_session(session), m_clipId(clip)
{
    setObjectName(QStringLiteral("MotionTrackingDialog"));
    const Clip* c = this->clip();
    setWindowTitle(tr("モーショントラッキング：%1").arg(c ? objectDisplayName(*c) : QString()));
    auto* v = new QVBoxLayout(this);

    // Tracks of this video.
    auto* top = new QHBoxLayout;
    m_tracks = new QComboBox(this);
    m_tracks->setObjectName(QStringLiteral("tracking.track"));
    m_newTrack = new QPushButton(tr("新しいトラック"), this);
    m_deleteTrack = new QPushButton(tr("削除"), this);
    top->addWidget(new QLabel(tr("トラック"), this));
    top->addWidget(m_tracks, 1);
    top->addWidget(m_newTrack);
    top->addWidget(m_deleteTrack);
    v->addLayout(top);

    m_view = new TrackView(this);
    v->addWidget(m_view, 1);
    auto* nav = new QHBoxLayout;
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setObjectName(QStringLiteral("tracking.frame"));
    m_frameLabel = new QLabel(this);
    m_frameLabel->setMinimumWidth(110);
    nav->addWidget(m_slider, 1);
    nav->addWidget(m_frameLabel);
    v->addLayout(nav);

    auto* settings = new QHBoxLayout;
    m_pattern = spinBox(this, "tracking.pattern", 8, 400, 40, tr(" px"));
    m_pattern->setToolTip(tr("追いかける模様の四角の大きさ（動画の画素）。目立つ角や模様が収まる大きさに"));
    m_search = spinBox(this, "tracking.search", 16, 1200, 120, tr(" px"));
    m_search->setToolTip(tr("次のフレームで探す範囲。動きが速いときは大きく（遅くなります）"));
    m_confidence = spinBox(this, "tracking.confidence", 10, 99, 60, QStringLiteral(" %"));
    m_confidence->setToolTip(tr("一致の度合いがこれより低いと、見失ったとして止まります"));
    settings->addWidget(new QLabel(tr("パターン"), this));
    settings->addWidget(m_pattern);
    settings->addWidget(new QLabel(tr("探索範囲"), this));
    settings->addWidget(m_search);
    settings->addWidget(new QLabel(tr("信頼度の下限"), this));
    settings->addWidget(m_confidence);
    settings->addStretch(1);
    v->addLayout(settings);

    auto* run = new QHBoxLayout;
    m_backward = new QPushButton(tr("◀ 後方へ追跡"), this);
    m_backward->setObjectName(QStringLiteral("tracking.backward"));
    m_forward = new QPushButton(tr("前方へ追跡 ▶"), this);
    m_forward->setObjectName(QStringLiteral("tracking.forward"));
    m_stop = new QPushButton(tr("停止"), this);
    m_stop->setEnabled(false);
    m_progress = new QProgressBar(this);
    m_progress->setTextVisible(false);
    m_progress->setMaximumHeight(10);
    run->addWidget(m_backward);
    run->addWidget(m_forward);
    run->addWidget(m_stop);
    run->addWidget(m_progress, 1);
    v->addLayout(run);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("tracking.status"));
    m_status->setWordWrap(true);
    v->addWidget(m_status);

    auto* applyBox = new QGroupBox(tr("適用"), this);
    auto* af = new QHBoxLayout(applyBox);
    m_target = new QComboBox(applyBox);
    m_target->setObjectName(QStringLiteral("tracking.target"));
    m_keepOffset = new QCheckBox(tr("今の位置を保つ"), applyBox);
    m_keepOffset->setChecked(true);
    m_keepOffset->setToolTip(tr("オン：適用先は今いる所から、追跡した点と同じように動く。オフ：追跡した点の上に乗る"));
    m_apply = new QPushButton(tr("位置に適用"), applyBox);
    m_apply->setObjectName(QStringLiteral("tracking.apply"));
    af->addWidget(new QLabel(tr("適用先"), applyBox));
    af->addWidget(m_target, 1);
    af->addWidget(m_keepOffset);
    af->addWidget(m_apply);
    v->addWidget(applyBox);

    m_timer = new QTimer(this);
    m_timer->setInterval(60);
    connect(m_timer, &QTimer::timeout, this, &MotionTrackingDialog::poll);
    connect(m_view, &TrackView::pointPlaced, this, [this](QPointF p) { placePoint(p.x(), p.y()); });
    connect(m_slider, &QSlider::valueChanged, this, [this](int f) { showFrame(f); });
    connect(m_forward, &QPushButton::clicked, this, [this] { startTracking(true); });
    connect(m_backward, &QPushButton::clicked, this, [this] { startTracking(false); });
    connect(m_stop, &QPushButton::clicked, this, [this] {
        if (m_job) {
            m_job->cancel();
        }
    });
    for (QSpinBox* s : {m_pattern, m_search}) {
        connect(s, &QSpinBox::valueChanged, this, [this](int) {
            m_view->setSizes(m_pattern->value(), m_search->value());
        });
    }
    connect(m_tracks, &QComboBox::activated, this, [this](int i) {
        const Clip* cl = this->clip();
        if (cl && i >= 0 && i < static_cast<int>(cl->motionTracks.size())) {
            m_track = cl->motionTracks[static_cast<std::size_t>(i)];
            m_pending.reset();
            m_pattern->setValue(m_track.patternSize);
            m_search->setValue(m_track.searchSize);
            refreshView();
        }
    });
    connect(m_newTrack, &QPushButton::clicked, this, [this] {
        const Clip* cl = this->clip();
        m_track = MotionTrack{};
        m_track.id = Uuid::generate();
        m_track.name = "トラック " + std::to_string((cl ? cl->motionTracks.size() : 0) + 1);
        m_pending.reset();
        reloadTracks();
        setStatus(tr("動画の上をクリックして、追いかける点（はっきりした角や模様）を決めてください"));
    });
    connect(m_deleteTrack, &QPushButton::clicked, this, [this] {
        const ClipId id = m_clipId;
        const Uuid track = m_track.id;
        m_session.editTimeline(tr("トラックの削除"), [&](Timeline& tl) { return edit::removeMotionTrack(tl, id, track); });
        const Clip* cl = this->clip();
        m_track = cl && !cl->motionTracks.empty() ? cl->motionTracks.front() : MotionTrack{};
        if (m_track.id.isNull()) {
            m_track.id = Uuid::generate();
            m_track.name = "トラック 1";
        }
        reloadTracks();
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        const QString chosen = m_target->currentData().toString();
        if (chosen.startsWith(QStringLiteral("effect:"))) {
            const QStringList parts = chosen.split(QLatin1Char(':'));
            if (const auto effect = parts.size() == 3 ? Uuid::parse(parts[1].toStdString()) : std::nullopt) {
                applyToEffectPoint(*effect, parts[2].toStdString(), m_keepOffset->isChecked());
            }
        } else if (const auto target = Uuid::parse(chosen.toStdString())) {
            applyTo(*target, m_keepOffset->isChecked());
        }
    });
    connect(&session, &AppSession::timelineChanged, this, [this] {
        if (!this->clip()) {
            close(); // the video object was removed
        }
    });

    // The video and the first track (or a new one).
    if (c && c->asset) {
        if (const MediaAsset* a = session.project().assets().find(*c->asset)) {
            std::string error;
            m_decoder = media::VideoDecoder::open(a->path, &error);
        }
    }
    if (c && !c->motionTracks.empty()) {
        m_track = c->motionTracks.front();
        m_pattern->setValue(m_track.patternSize);
        m_search->setValue(m_track.searchSize);
    } else {
        m_track.id = Uuid::generate();
        m_track.name = "トラック 1";
    }
    m_slider->setRange(0, c ? static_cast<int>(std::max<std::int64_t>(0, c->duration - 1)) : 0);
    const std::int64_t at = c ? std::clamp<std::int64_t>(session.timelineController().playhead() - c->start, 0,
                                                         std::max<std::int64_t>(0, c->duration - 1))
                              : 0;
    reloadTracks();
    m_view->setSizes(m_pattern->value(), m_search->value());
    {
        const QSignalBlocker b(m_slider);
        m_slider->setValue(static_cast<int>(at));
    }
    showFrame(at);
    if (!m_decoder) {
        setStatus(tr("動画を開けません。素材のファイルを確認してください"), true);
        m_forward->setEnabled(false);
        m_backward->setEnabled(false);
    } else if (m_track.points.empty()) {
        setStatus(tr("動画の上をクリックして、追いかける点（はっきりした角や模様）を決めてください"));
    }
    resize(820, 640);
}

MotionTrackingDialog::~MotionTrackingDialog() = default;

const Clip* MotionTrackingDialog::clip() const
{
    return m_session.timeline().findClip(m_clipId);
}

void MotionTrackingDialog::reloadTracks()
{
    const Clip* c = clip();
    {
        const QSignalBlocker b(m_tracks);
        m_tracks->clear();
        int current = -1;
        if (c) {
            for (const MotionTrack& t : c->motionTracks) {
                if (t.id == m_track.id) {
                    current = m_tracks->count();
                }
                m_tracks->addItem(QString::fromStdString(t.name) + tr("（%1 フレーム）").arg(t.points.size()));
            }
        }
        if (current < 0) {
            m_tracks->addItem(QString::fromStdString(m_track.name) + tr("（未追跡）"));
            current = m_tracks->count() - 1;
        }
        m_tracks->setCurrentIndex(current);
    }
    m_deleteTrack->setEnabled(c && std::any_of(c->motionTracks.begin(), c->motionTracks.end(),
                                                [&](const MotionTrack& t) { return t.id == m_track.id; }));
    // Targets: every other object with a placement.
    const QString previous = m_target->currentData().toString();
    const QSignalBlocker b(m_target);
    m_target->clear();
    // Points of effects on this video (e.g. 部分ぼかし's centre): they follow the feature in the picture.
    if (c) {
        for (const Effect& e : c->effects) {
            const EffectInfo* info = findEffectInfo(e.type);
            if (!info) {
                continue;
            }
            for (const EffectParamInfo& p : info->params) {
                if (p.type == EffectParamType::Point && p.previewHandle &&
                    p.handleOrigin == EffectParamInfo::HandleOrigin::ImageCenter) {
                    m_target->addItem(tr("この動画：%1（%2）").arg(QString::fromStdString(info->name), QString::fromStdString(p.label)),
                                      QStringLiteral("effect:%1:%2").arg(QString::fromStdString(e.id.toString()),
                                                                         QString::fromStdString(p.key)));
                }
            }
        }
    }
    for (const Track& t : m_session.timeline().tracks) {
        for (const Clip& other : t.clips) {
            if (other.id != m_clipId && isVisual(other.kind)) {
                m_target->addItem(objectDisplayName(other), QString::fromStdString(other.id.toString()));
            }
        }
    }
    m_target->setCurrentIndex(std::max(0, m_target->findData(previous)));
    m_apply->setEnabled(m_target->count() > 0 && !m_track.points.empty());
}

void MotionTrackingDialog::showFrame(std::int64_t localFrame)
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    m_frame = std::clamp<std::int64_t>(localFrame, 0, std::max<std::int64_t>(0, c->duration - 1));
    if (m_slider->value() != m_frame) {
        const QSignalBlocker b(m_slider);
        m_slider->setValue(static_cast<int>(m_frame));
    }
    m_pending.reset();
    QImage image;
    if (m_decoder) {
        const auto offset = frameToTime(m_frame, m_session.frameRate());
        const Time t = offset ? c->sourceIn.checkedAdd(*offset).value_or(c->sourceIn) : c->sourceIn;
        if (auto img = m_decoder->frameAt(t)) {
            image = QImage(img->pixels.data(), img->width, img->height, img->width * 4, QImage::Format_RGBA8888).copy();
        }
    }
    m_view->setFrame(image);
    m_frameLabel->setText(tr("フレーム %1 / %2").arg(m_frame).arg(c->duration - 1));
    refreshView();
}

void MotionTrackingDialog::refreshView()
{
    m_view->setPoints(m_track.points, m_frame);
    std::optional<QPointF> point = m_pending;
    if (!point) {
        if (const auto it = m_track.points.find(m_frame); it != m_track.points.end()) {
            point = QPointF(it->second.x, it->second.y);
        }
    }
    m_view->setPoint(point);
}

void MotionTrackingDialog::placePoint(double x, double y)
{
    if (m_job) {
        return;
    }
    m_pending = QPointF(x, y);
    refreshView();
    setStatus(tr("この位置から「前方へ追跡」または「後方へ追跡」を押してください"));
}

bool MotionTrackingDialog::startTracking(bool forward)
{
    const Clip* c = clip();
    if (m_job || !c || !c->asset) {
        return false;
    }
    std::optional<QPointF> start = m_pending;
    if (!start) {
        if (const auto it = m_track.points.find(m_frame); it != m_track.points.end()) {
            start = QPointF(it->second.x, it->second.y);
        }
    }
    if (!start) {
        setStatus(tr("先に動画の上をクリックして、追いかける点を決めてください"), true);
        return false;
    }
    const MediaAsset* a = m_session.project().assets().find(*c->asset);
    if (!a) {
        return false;
    }
    MotionTrackingJob::Input in;
    in.path = a->path;
    in.sourceIn = c->sourceIn;
    in.rate = m_session.frameRate();
    in.startFrame = m_frame;
    in.endFrame = forward ? c->duration - 1 : 0;
    in.x = start->x();
    in.y = start->y();
    in.settings.patternSize = m_pattern->value();
    in.settings.searchSize = std::max(m_search->value(), m_pattern->value() + 4);
    in.settings.minConfidence = m_confidence->value() / 100.0;
    m_track.patternSize = in.settings.patternSize;
    m_track.searchSize = in.settings.searchSize;
    m_jobForward = forward;
    m_jobStart = m_frame;
    m_job = std::make_unique<MotionTrackingJob>(in);
    m_pending.reset();
    for (QWidget* w : std::initializer_list<QWidget*>{m_forward, m_backward, m_tracks, m_newTrack, m_deleteTrack,
                                                      m_apply, m_slider}) {
        w->setEnabled(false);
    }
    m_stop->setEnabled(true);
    setStatus(tr("追跡しています…"));
    m_timer->start();
    return true;
}

void MotionTrackingDialog::poll()
{
    if (!m_job) {
        m_timer->stop();
        return;
    }
    const MotionTrackingJob::State s = m_job->state();
    m_progress->setMaximum(static_cast<int>(std::max<std::int64_t>(1, s.total)));
    m_progress->setValue(static_cast<int>(s.done));
    // Show the newest point while it runs.
    if (!s.points.empty()) {
        const auto& last = m_jobForward ? *s.points.rbegin() : *s.points.begin();
        std::map<std::int64_t, TrackPoint> shown = m_track.points;
        for (const auto& [f, p] : s.points) {
            shown[f] = p;
        }
        m_view->setPoints(shown, last.first);
        m_view->setPoint(QPointF(last.second.x, last.second.y));
    }
    if (s.finished) {
        finishJob();
    }
}

void MotionTrackingDialog::waitForTracking()
{
    if (m_job) {
        m_job->wait();
        finishJob();
    }
}

void MotionTrackingDialog::finishJob()
{
    m_timer->stop();
    const MotionTrackingJob::State s = m_job->state();
    m_job.reset();
    for (QWidget* w : std::initializer_list<QWidget*>{m_forward, m_backward, m_tracks, m_newTrack, m_slider}) {
        w->setEnabled(true);
    }
    m_stop->setEnabled(false);
    if (!s.error.empty()) {
        setStatus(tr("追跡できませんでした：%1").arg(QString::fromStdString(s.error)), true);
        reloadTracks();
        return;
    }
    // The new points replace the old ones over the frames this run covered.
    const std::int64_t reached = s.points.empty() ? m_jobStart
                                 : m_jobForward   ? s.points.rbegin()->first
                                                  : s.points.begin()->first;
    const std::int64_t endCovered = s.lostAt ? *s.lostAt : reached;
    const std::int64_t lo = std::min(m_jobStart, endCovered), hi = std::max(m_jobStart, endCovered);
    std::erase_if(m_track.points, [&](const auto& kv) { return kv.first >= lo && kv.first <= hi; });
    for (const auto& [f, p] : s.points) {
        m_track.points[f] = p;
    }
    const ClipId id = m_clipId;
    const MotionTrack track = m_track;
    const auto r = m_session.editTimeline(tr("モーショントラッキング"),
                                          [&](Timeline& tl) { return edit::setMotionTrack(tl, id, track); });
    reloadTracks();
    showFrame(s.lostAt ? reached : (m_jobForward ? hi : lo));
    if (!r) {
        setStatus(tr("結果を保存できません：%1").arg(QString::fromStdString(r.error)), true);
    } else if (s.featureless) {
        setStatus(tr("模様の少ない場所です。はっきりした角や模様の上に点を置くと安定します"), true);
    } else if (s.lostAt) {
        setStatus(tr("フレーム %1 で見失いました（一致度 %2%）。点を置き直して続きを追跡できます")
                      .arg(*s.lostAt)
                      .arg(static_cast<int>(s.lostConfidence * 100)),
                  true);
    } else if (s.cancelled) {
        setStatus(tr("停止しました（%1 フレーム）").arg(s.points.size()));
    } else {
        setStatus(tr("%1 フレームを追跡しました").arg(s.points.size()));
    }
}

bool MotionTrackingDialog::applyTo(const ClipId& target, bool keepOffset)
{
    const Clip* source = clip();
    const Clip* t = m_session.timeline().findClip(target);
    if (!source || !t) {
        return false;
    }
    std::string error;
    const auto keys = render::trackToTarget(m_session.project(), *source, m_track, *t, keepOffset, &error);
    if (keys.empty()) {
        setStatus(tr("適用できません：%1").arg(QString::fromStdString(error)), true);
        return false;
    }
    const auto r = m_session.editTimeline(tr("トラッキングの適用"), [&](Timeline& tl) {
        for (const render::TrackKey& k : keys) {
            for (const auto& [path, value] : {std::pair{param::kX, k.x}, std::pair{param::kY, k.y}}) {
                if (auto e = edit::setKeyframe(tl, target, path, Keyframe{k.frame, std::round(value * 100.0) / 100.0,
                                                                          Interpolation::Linear});
                    !e) {
                    return e;
                }
            }
        }
        return EditResult::success();
    });
    if (!r) {
        setStatus(tr("適用できません：%1").arg(QString::fromStdString(r.error)), true);
        return false;
    }
    setStatus(tr("「%1」の位置に %2 フレーム分のキーフレームを打ちました").arg(objectDisplayName(*t)).arg(keys.size()));
    return true;
}

bool MotionTrackingDialog::applyToEffectPoint(const Uuid& effect, const std::string& key, bool keepOffset)
{
    const Clip* video = clip();
    if (!video) {
        return false;
    }
    std::string error;
    const auto keys = render::trackToEffectPoint(m_session.project(), *video, m_track, effect, key, keepOffset, &error);
    if (keys.empty()) {
        setStatus(tr("適用できません：%1").arg(QString::fromStdString(error)), true);
        return false;
    }
    const ClipId id = m_clipId;
    const auto r = m_session.editTimeline(tr("トラッキングの適用"), [&](Timeline& tl) {
        for (const render::TrackKey& k : keys) {
            for (const auto& [axis, value] : {std::pair{".x", k.x}, std::pair{".y", k.y}}) {
                if (auto e = edit::setKeyframe(tl, id, param::effect(effect, key + axis),
                                               Keyframe{k.frame, std::round(value * 100.0) / 100.0, Interpolation::Linear});
                    !e) {
                    return e;
                }
            }
        }
        return EditResult::success();
    });
    if (!r) {
        setStatus(tr("適用できません：%1").arg(QString::fromStdString(r.error)), true);
        return false;
    }
    setStatus(tr("エフェクトの点に %1 フレーム分のキーフレームを打ちました").arg(keys.size()));
    return true;
}

QString MotionTrackingDialog::status() const
{
    return m_status->text();
}

std::optional<MotionTrack> MotionTrackingDialog::currentTrack() const
{
    return m_track;
}

void MotionTrackingDialog::setStatus(const QString& text, bool warning)
{
    m_status->setText(text);
    m_status->setProperty("role", warning ? QStringLiteral("warning") : QStringLiteral("muted"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
}

} // namespace destiny::ui
