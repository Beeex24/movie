#include "CameraProperties.h"

#include "AppSession.h"
#include "PropertyWidgets.h"

#include "keyframes/KeyframeButton.h"
#include "keyframes/MotionButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include "destiny/model/CameraTargets.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Space3D.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>

namespace destiny::ui {

using namespace destiny::model;
using edit::kMaxCameraZoom;
using edit::kMaxFocalLength;
using edit::kMinCameraZoom;
using edit::kMinFocalLength;

namespace {

QDoubleSpinBox* spin(QWidget* parent, const char* name, double min, double max, int decimals, double step,
                     const QString& suffix)
{
    QDoubleSpinBox* s = makeSpin(parent, min, max, decimals, step, suffix);
    s->setObjectName(QString::fromLatin1(name));
    return s;
}

} // namespace

CameraProperties::CameraProperties(AppSession& session, QWidget* parent)
    : QGroupBox(tr("カメラ"), parent), m_session(session)
{
    setObjectName(QStringLiteral("prop.cameraGroup"));
    m_form = new QFormLayout(this);
    m_form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setContentsMargins(10, 14, 10, 10);
    m_form->setHorizontalSpacing(10);
    m_form->setVerticalSpacing(6);

    const QString px = tr(" px");
    const QString deg = QStringLiteral(" °");
    m_x = spin(this, "camera.x", -1e6, 1e6, 1, 10, px);
    m_y = spin(this, "camera.y", -1e6, 1e6, 1, 10, px);
    m_z = spin(this, "camera.z", -1e6, 1e6, 1, 10, px);
    m_rotationX = spin(this, "camera.rotationX", -36000, 36000, 1, 1, deg);
    m_rotationY = spin(this, "camera.rotationY", -36000, 36000, 1, 1, deg);
    m_rotationZ = spin(this, "camera.rotationZ", -36000, 36000, 1, 1, deg);
    m_focal = spin(this, "camera.focalLength", kMinFocalLength, kMaxFocalLength, 1, 10, px);
    m_focal->setToolTip(tr("この距離にある物が、拡大率 100% と同じ大きさに写ります（既定 1024 px）"));
    m_fieldOfView = spin(this, "camera.fieldOfView", 0.1, 179.9, 1, 1, deg);
    m_fieldOfView->setToolTip(tr("横方向の視野角。焦点距離とプロジェクトの幅から決まり、変えると焦点距離が変わります"));
    m_zoom = spin(this, "camera.zoom", kMinCameraZoom * 100, kMaxCameraZoom * 100, 0, 5, QStringLiteral(" %"));
    m_zoom->setToolTip(tr("焦点距離の倍率。カメラを動かさずに大きく・小さく写します"));
    m_useTarget = new QCheckBox(tr("注視点を見る"), this);
    m_useTarget->setObjectName(QStringLiteral("camera.useTarget"));
    m_useTarget->setToolTip(tr("オンにすると、カメラは常に注視点の方を向きます（X回転・Y回転は使わず、Z回転は傾き）"));
    m_targetX = spin(this, "camera.targetX", -1e6, 1e6, 1, 10, px);
    m_targetY = spin(this, "camera.targetY", -1e6, 1e6, 1, 10, px);
    m_targetZ = spin(this, "camera.targetZ", -1e6, 1e6, 1, 10, px);
    m_targetLayers = new QSpinBox(this);
    m_targetLayers->setObjectName(QStringLiteral("camera.targetLayers"));
    m_targetLayers->setRange(0, edit::kMaxCameraTargetLayers);
    m_targetLayers->setSpecialValueText(tr("下のすべて"));
    m_targetLayers->setKeyboardTracking(false);
    m_targetLayers->setAlignment(Qt::AlignRight);
    m_targetLayers->setToolTip(tr("このカメラのすぐ下から何レイヤー分を撮影するか（0 = 下のすべて）。\n"
                                  "撮影されるのは拡張描画（3D）で「カメラの対象外」にしていないオブジェクトだけです"));
    m_note = new QLabel(this);
    m_note->setProperty("role", QStringLiteral("muted"));
    m_note->setWordWrap(true);

    using namespace model::param;
    m_form->addRow(tr("X"), withKey(m_x, kCameraX));
    m_form->addRow(tr("Y"), withKey(m_y, kCameraY));
    m_form->addRow(tr("Z"), withKey(m_z, kCameraZ));
    m_form->addRow(tr("X回転"), withKey(m_rotationX, kCameraRotationX));
    m_form->addRow(tr("Y回転"), withKey(m_rotationY, kCameraRotationY));
    m_rotationZLabel = new QLabel(tr("Z回転"), this);
    m_form->addRow(m_rotationZLabel, withKey(m_rotationZ, kCameraRotationZ));
    m_form->addRow(tr("焦点距離"), withKey(m_focal, kCameraFocalLength));
    m_form->addRow(tr("視野角"), withKey(m_fieldOfView, kCameraFocalLength)); // animated through the focal length
    m_form->addRow(tr("ズーム"), withKey(m_zoom, kCameraZoom));
    m_form->addRow(QString(), m_useTarget);
    m_form->addRow(tr("注視点 X"), withKey(m_targetX, kCameraTargetX));
    m_form->addRow(tr("注視点 Y"), withKey(m_targetY, kCameraTargetY));
    m_form->addRow(tr("注視点 Z"), withKey(m_targetZ, kCameraTargetZ));
    m_form->addRow(tr("対象レイヤー数"), m_targetLayers);
    m_form->addRow(QString(), m_note);

    using Member = double CameraSettings::*;
    const std::pair<QDoubleSpinBox*, std::pair<const char*, Member>> plain[] = {
        {m_x, {"x", &CameraSettings::x}},
        {m_y, {"y", &CameraSettings::y}},
        {m_z, {"z", &CameraSettings::z}},
        {m_rotationX, {"rotationX", &CameraSettings::rotationX}},
        {m_rotationY, {"rotationY", &CameraSettings::rotationY}},
        {m_rotationZ, {"rotationZ", &CameraSettings::rotationZ}},
        {m_focal, {"focalLength", &CameraSettings::focalLength}},
        {m_targetX, {"targetX", &CameraSettings::targetX}},
        {m_targetY, {"targetY", &CameraSettings::targetY}},
        {m_targetZ, {"targetZ", &CameraSettings::targetZ}},
    };
    for (const auto& [box, what] : plain) {
        const auto [field, member] = what;
        connect(box, &QDoubleSpinBox::valueChanged, this,
                [this, field, member](double v) { change(field, [&](CameraSettings& c) { c.*member = v; }); });
    }
    connect(m_fieldOfView, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const double width = std::max(1, m_session.project().settings.width);
        change("focalLength", [&](CameraSettings& c) {
            c.focalLength = std::clamp(render::focalForFieldOfView(v, width), kMinFocalLength, kMaxFocalLength);
        });
    });
    connect(m_zoom, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { change("zoom", [&](CameraSettings& c) { c.zoom = v / 100.0; }); });
    connect(m_useTarget, &QCheckBox::toggled, this,
            [this](bool on) { change("useTarget", [&](CameraSettings& c) { c.useTarget = on; }); });

    connect(m_targetLayers, &QSpinBox::valueChanged, this,
            [this](int v) { change("targetLayers", [&](CameraSettings& c) { c.targetLayers = v; }); });
    connect(&session, &AppSession::timelineChanged, this, &CameraProperties::reload);
    // The note says what the camera films at the playhead.
    connect(&session.timelineController(), &TimelineController::playheadChanged, this, &CameraProperties::reload);
    connect(&session, &AppSession::settingsChanged, this, &CameraProperties::reload);
}

QWidget* CameraProperties::withKey(QWidget* control, const char* path)
{
    auto* w = new QWidget(this);
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    l->addWidget(control, 1);
    auto* key = new KeyframeButton(m_session, w);
    key->setObjectName(QStringLiteral("key.") + QString::fromLatin1(path));
    l->addWidget(key);
    l->addWidget(new MotionButton(m_session, key, w));
    m_keys.emplace(path, key);
    return w;
}

std::int64_t CameraProperties::localFrame(const Clip& clip) const
{
    return clipLocalFrame(clip, m_session.timelineController().playhead());
}

void CameraProperties::showClip(const std::optional<Uuid>& clip)
{
    m_clip = clip;
    reload();
}

void CameraProperties::change(const std::string& field, const std::function<void(CameraSettings&)>& fn)
{
    const Clip* c = m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
    if (!c || c->kind != ClipKind::Camera) {
        return;
    }
    // Values as shown at the playhead; animated values get a keyframe there.
    const std::int64_t local = localFrame(*c);
    const CameraSettings now = cameraSettingsAt(*c, static_cast<double>(local));
    CameraSettings next = now;
    fn(next);
    if (next == now) {
        return;
    }
    const Uuid id = c->id;
    m_session.editTimeline(tr("カメラの変更"),
                           [&](Timeline& tl) { return edit::applyCameraAt(tl, id, local, next); },
                           "camera:" + id.toString() + ":" + field + "@" + std::to_string(local));
    reload(); // a refused value is put back
}

void CameraProperties::reload()
{
    const Clip* c = m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
    const bool camera = c && c->kind == ClipKind::Camera;
    setVisible(camera);
    for (auto& [path, key] : m_keys) {
        key->setTarget(camera ? std::optional<Uuid>(c->id) : std::nullopt, path);
    }
    if (!camera) {
        return;
    }
    const CameraSettings s = cameraSettingsAt(*c, static_cast<double>(localFrame(*c))); // as at the playhead
    setQuietly(m_x, s.x);
    setQuietly(m_y, s.y);
    setQuietly(m_z, s.z);
    setQuietly(m_rotationX, s.rotationX);
    setQuietly(m_rotationY, s.rotationY);
    setQuietly(m_rotationZ, s.rotationZ);
    setQuietly(m_focal, s.focalLength);
    const double width = std::max(1, m_session.project().settings.width);
    setQuietly(m_fieldOfView, render::fieldOfViewForFocal(s.focalLength, width));
    setQuietly(m_zoom, s.zoom * 100.0);
    {
        const QSignalBlocker b(m_useTarget);
        m_useTarget->setChecked(s.useTarget);
    }
    setQuietly(m_targetX, s.targetX);
    setQuietly(m_targetY, s.targetY);
    setQuietly(m_targetZ, s.targetZ);
    // Rows that do not apply are hidden: rotation X/Y while looking at the target.
    // (Each box sits in a row widget together with its keyframe button.)
    m_form->setRowVisible(m_rotationX->parentWidget(), !s.useTarget);
    m_form->setRowVisible(m_rotationY->parentWidget(), !s.useTarget);
    for (QDoubleSpinBox* t : {m_targetX, m_targetY, m_targetZ}) {
        m_form->setRowVisible(t->parentWidget(), s.useTarget);
    }
    m_rotationZLabel->setText(s.useTarget ? tr("傾き（Z回転）") : tr("Z回転"));
    {
        const QSignalBlocker b(m_targetLayers);
        m_targetLayers->setValue(s.targetLayers);
    }
    // What it films at the playhead (the same rules as the renderer).
    const Timeline& tl = m_session.timeline();
    const std::int64_t playhead = m_session.timelineController().playhead();
    QString status;
    if (playhead < c->start || playhead >= c->end()) {
        status = tr("再生位置はこのカメラの時間の外です。");
    } else if (!c->enabled) {
        status = tr("このカメラは無効になっています。");
    } else {
        const CameraAssignment a = cameraAt(tl, playhead);
        if (a.camera != c->id) {
            status = tr("この時刻は上のレイヤーのカメラが優先されるため、このカメラは使われていません（同時に使えるカメラは 1 つ）。");
        } else if (a.lastLayer < a.firstLayer) {
            status = tr("下にレイヤーがないため、撮影するオブジェクトはありません。");
        } else {
            status = tr("レイヤー %1〜%2 の拡張描画（3D）のオブジェクトを撮影します。現在 %3 個。")
                         .arg(a.firstLayer)
                         .arg(a.lastLayer)
                         .arg(filmedClips(tl, playhead).size());
        }
    }
    m_note->setText(status + tr("\n標準描画のオブジェクトと「カメラの対象外」のオブジェクトは撮影しません。"));
}

} // namespace destiny::ui
