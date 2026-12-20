#include "PropertiesPanel.h"

#include "CameraProperties.h"
#include "LinkProperties.h"
#include "CustomObjectProperties.h"

#include "AppSession.h"
#include "PropertyWidgets.h"
#include "keyframes/KeyframeButton.h"
#include "keyframes/MotionButton.h"
#include "media/Paths.h"
#include "panels/EmptyState.h"
#include "timeline/TimelineController.h"

#include "destiny/core/Timecode.h"
#include "destiny/model/Animate.h"
#include "destiny/model/CameraTargets.h"
#include "destiny/render/FramePlan.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>
#include <tuple>

namespace destiny::ui {

using namespace destiny::model;

namespace {

QFormLayout* makeForm(QGroupBox* box)
{
    auto* form = new QFormLayout(box);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(10, 14, 10, 10);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(6);
    return form;
}

QWidget* row(QWidget* parent, std::initializer_list<QWidget*> widgets)
{
    auto* w = new QWidget(parent);
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    for (QWidget* x : widgets) {
        l->addWidget(x);
    }
    l->addStretch(1);
    return w;
}

template <typename T>
T* named(T* w, const char* name)
{
    w->setObjectName(QString::fromLatin1(name));
    return w;
}

QString tc(std::int64_t frames, const FrameRate& rate)
{
    const auto t = frameToTime(frames, rate);
    return QString::fromStdString(t ? formatTimecode(*t, rate) : std::string());
}

} // namespace

PropertiesPanel::PropertiesPanel(AppSession& session, QWidget* parent) : QWidget(parent), m_session(session)
{
    setObjectName(QStringLiteral("PanelBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_pages = new QStackedWidget(this);
    outer->addWidget(m_pages);

    m_pages->addWidget(new EmptyState(IconId::Properties, tr("選択されていません"),
                                      tr("タイムラインかプレビューでクリップを選択すると、"
                                         "位置・サイズ・回転・透明度などを編集できます")));
    m_multiLabel = new QLabel(m_pages);
    m_multiLabel->setAlignment(Qt::AlignCenter);
    m_multiLabel->setProperty("role", QStringLiteral("muted"));
    m_pages->addWidget(m_multiLabel);

    auto* scroll = new QScrollArea(m_pages);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* host = new QWidget(scroll);
    host->setObjectName(QStringLiteral("PanelBody"));
    auto* v = new QVBoxLayout(host);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(10);
    m_title = new QLabel(host);
    m_title->setProperty("role", QStringLiteral("emptyTitle"));
    m_subtitle = new QLabel(host);
    m_subtitle->setProperty("role", QStringLiteral("muted"));
    m_lockNote = new QLabel(tr("このトラックはロックされているため編集できません"), host);
    m_lockNote->setProperty("role", QStringLiteral("warning"));
    m_lockNote->setWordWrap(true);
    v->addWidget(m_title);
    v->addWidget(m_subtitle);
    v->addWidget(m_lockNote);
    buildTiming(host);
    m_camera = new CameraProperties(session, host);
    m_camera->hide();
    m_custom = new CustomObjectProperties(session, host);
    m_custom->hide();
    buildTransform(host);
    m_link = new LinkProperties(session, host);
    buildFade(host);
    buildAudio(host);
    buildText(host);
    for (QGroupBox* g : {m_timing, static_cast<QGroupBox*>(m_camera), static_cast<QGroupBox*>(m_custom), m_transform,
                         static_cast<QGroupBox*>(m_link), m_fade, m_audio, m_text}) {
        v->addWidget(g);
    }
    v->addStretch(1);
    scroll->setWidget(host);
    m_pages->addWidget(scroll);

    connect(&session.timelineController(), &TimelineController::selectionChanged, this, &PropertiesPanel::reload);
    connect(&session, &AppSession::timelineChanged, this, &PropertiesPanel::reload);
    connect(&session, &AppSession::settingsChanged, this, &PropertiesPanel::reload);
    // Animated values are shown as they are at the playhead.
    connect(&session.timelineController(), &TimelineController::playheadChanged, this, &PropertiesPanel::reload);
    reload();
}

// ---- editing helpers -----------------------------------------------------------------------

const Clip* PropertiesPanel::clip() const
{
    return m_clip ? m_session.timeline().findClip(*m_clip) : nullptr;
}

std::optional<Uuid> PropertiesPanel::linkedAudio() const
{
    const Clip* c = clip();
    if (!c || !c->link || c->kind == ClipKind::Audio) {
        return std::nullopt;
    }
    for (const auto& id : withLinkedClips(m_session.timeline(), {c->id})) {
        if (const Clip* o = m_session.timeline().findClip(id); o && o->kind == ClipKind::Audio) {
            return id;
        }
    }
    return std::nullopt;
}

void PropertiesPanel::commit(const QString& label, const std::string& field,
                             const std::function<EditResult(Timeline&)>& fn)
{
    if (!m_clip) {
        return;
    }
    m_session.editTimeline(label, fn, "prop:" + m_clip->toString() + ":" + field);
    reload(); // a refused edit puts the real value back into the control
}

void PropertiesPanel::commitTransform(const std::string& field, const std::function<void(Transform&)>& change)
{
    const Clip* c = clip();
    if (!c) {
        return;
    }
    Transform t = currentTransform();
    change(t);
    const Uuid id = c->id;
    const std::int64_t local = localFrame();
    // Keyframed values get a keyframe at the playhead, others change directly.
    // The frame is part of the merge key: edits at different frames are separate steps.
    commit(tr("配置の変更"), "transform." + field + "@" + std::to_string(local),
           [&](Timeline& tl) { return edit::applyTransformAt(tl, id, local, t); });
}

std::int64_t PropertiesPanel::localFrame() const
{
    const Clip* c = clip();
    return c ? clipLocalFrame(*c, m_session.timelineController().playhead()) : 0;
}

Transform PropertiesPanel::currentTransform() const
{
    const Clip* c = clip();
    return c ? transformAt(*c, static_cast<double>(localFrame())) : Transform{};
}

QWidget* PropertiesPanel::withKey(QWidget* control, KeyframeButton* key)
{
    auto* w = new QWidget(control->parentWidget());
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    l->addWidget(control, 1);
    l->addWidget(key);
    l->addWidget(new MotionButton(m_session, key, w));
    return w;
}

void PropertiesPanel::commitText(const std::string& field, const std::function<void(std::string&, TextStyle&)>& change)
{
    const Clip* c = clip();
    if (!c || c->kind != ClipKind::Text) {
        return;
    }
    std::string text = c->text;
    TextStyle style = c->textStyle;
    change(text, style);
    const Uuid id = c->id;
    commit(tr("テキストの変更"), "text." + field, [&](Timeline& tl) { return edit::setText(tl, id, text, style); });
}

// ---- sections ----------------------------------------------------------------------------------

void PropertiesPanel::buildTiming(QWidget* host)
{
    m_timing = new QGroupBox(tr("時間"), host);
    auto* form = makeForm(m_timing);
    m_start = named(new QSpinBox(m_timing), "prop.start");
    m_length = named(new QSpinBox(m_timing), "prop.length");
    for (QSpinBox* s : {m_start, m_length}) {
        s->setRange(0, 100'000'000);
        s->setKeyboardTracking(false);
        s->setToolTip(tr("フレーム数"));
        s->setAlignment(Qt::AlignRight);
    }
    m_length->setMinimum(1);
    m_timingInfo = new QLabel(m_timing);
    m_timingInfo->setProperty("role", QStringLiteral("muted"));
    m_timingInfo->setWordWrap(true);
    form->addRow(tr("開始フレーム"), m_start);
    form->addRow(tr("長さ（フレーム）"), m_length);
    form->addRow(QString(), m_timingInfo);

    connect(m_start, &QSpinBox::valueChanged, this, [this](int v) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const std::int64_t delta = v - c->start;
        const Uuid id = c->id;
        const TrackKind kind = trackKindFor(c->kind);
        commit(tr("クリップの移動"), "start", [&](Timeline& tl) {
            return edit::moveClips(tl, withLinkedClips(tl, {id}), delta, 0, kind);
        });
    });
    connect(m_length, &QSpinBox::valueChanged, this, [this](int v) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Uuid id = c->id;
        const std::int64_t end = c->start + v;
        auto& controller = m_session.timelineController();
        commit(tr("クリップの長さ変更"), "length",
               [&](Timeline& tl) { return controller.previewTrim(tl, id, false, end); });
    });
}

void PropertiesPanel::buildTransform(QWidget* host)
{
    m_transform = new QGroupBox(tr("配置"), host);
    auto* form = makeForm(m_transform);
    m_x = named(makeSpin(m_transform, -100000, 100000, 1, 1, tr(" px")), "prop.x");
    m_y = named(makeSpin(m_transform, -100000, 100000, 1, 1, tr(" px")), "prop.y");
    m_scaleX = named(makeSpin(m_transform, 0.1, 10000, 1, 1, QStringLiteral(" %")), "prop.scaleX");
    m_scaleY = named(makeSpin(m_transform, 0.1, 10000, 1, 1, QStringLiteral(" %")), "prop.scaleY");
    m_keepAspect = named(new QCheckBox(tr("縦横比を固定"), m_transform), "prop.keepAspect");
    m_keepAspect->setChecked(true);
    m_width = named(makeSpin(m_transform, 1, 1000000, 0, 1, tr(" px")), "prop.width");
    m_height = named(makeSpin(m_transform, 1, 1000000, 0, 1, tr(" px")), "prop.height");
    m_rotation = named(makeSpin(m_transform, -36000, 36000, 1, 1, QStringLiteral(" °")), "prop.rotation");
    m_opacity = named(makeSpin(m_transform, 0, 100, 0, 5, QStringLiteral(" %")), "prop.opacity");
    m_renderMode = named(new QComboBox(m_transform), "prop.renderMode");
    m_renderMode->addItem(tr("標準描画"), static_cast<int>(RenderMode::Standard));
    m_renderMode->addItem(tr("拡張描画（3D）"), static_cast<int>(RenderMode::Extended));
    m_renderMode->setToolTip(tr("拡張描画：オブジェクトを 3D 空間の板として置き、奥行き（Z）と X・Y 軸の回転を使えます。\n"
                                "切り替えても位置・拡大率・回転・不透明度はそのまま残ります"));
    m_blendMode = named(new QComboBox(m_transform), "prop.blendMode");
    // AviUtl's names and order.
    const std::pair<BlendMode, QString> blendNames[] = {
        {BlendMode::Normal, tr("通常")},        {BlendMode::Add, tr("加算")},
        {BlendMode::Subtract, tr("減算")},      {BlendMode::Multiply, tr("乗算")},
        {BlendMode::Screen, tr("スクリーン")},  {BlendMode::Overlay, tr("オーバーレイ")},
        {BlendMode::Lighten, tr("比較(明)")},   {BlendMode::Darken, tr("比較(暗)")},
        {BlendMode::Luminosity, tr("輝度")},    {BlendMode::Color, tr("色差")},
        {BlendMode::LinearBurn, tr("陰影")},    {BlendMode::LinearLight, tr("明暗")},
        {BlendMode::Difference, tr("差分")},
    };
    for (const auto& [mode, name] : blendNames) {
        m_blendMode->addItem(name, static_cast<int>(mode));
    }
    m_blendMode->setToolTip(tr("下のレイヤーとの合成のしかた。拡張描画（3D）で通常以外にすると、"
                               "前後の 3D オブジェクトとの奥行きの重なりは計算せず、レイヤーの順に重ねます"));
    m_trackMatte = named(new QComboBox(m_transform), "prop.trackMatte");
    m_trackMatte->addItem(tr("なし"), static_cast<int>(TrackMatte::None));
    m_trackMatte->addItem(tr("アルファマット"), static_cast<int>(TrackMatte::Alpha));
    m_trackMatte->addItem(tr("アルファ反転マット"), static_cast<int>(TrackMatte::AlphaInverted));
    m_trackMatte->addItem(tr("ルミナンスマット"), static_cast<int>(TrackMatte::Luma));
    m_trackMatte->addItem(tr("ルミナンス反転マット"), static_cast<int>(TrackMatte::LumaInverted));
    m_trackMatte->setToolTip(tr("すぐ上の映像トラックのオブジェクトを型（マット）にして、その形（アルファ）や明るさ（ルミナンス）の"
                                "部分だけを表示します。反転はその逆。マットにしたオブジェクトは表示しません"));
    m_matteKeep = named(new QCheckBox(tr("マットのオブジェクトも表示"), m_transform), "prop.matteKeep");
    m_z = named(makeSpin(m_transform, -100000, 100000, 1, 10, tr(" px")), "prop.z");
    m_z->setToolTip(tr("奥行き。プラスで奥へ、マイナスで手前へ（-1024 px で視点の位置）"));
    m_scaleZ = named(makeSpin(m_transform, 0.1, 10000, 1, 1, QStringLiteral(" %")), "prop.scaleZ");
    m_scaleZ->setToolTip(tr("奥行き方向の拡大率。板状のオブジェクトでは、アンカー Z の距離に効きます"));
    m_rotationX = named(makeSpin(m_transform, -36000, 36000, 1, 1, QStringLiteral(" °")), "prop.rotationX");
    m_rotationY = named(makeSpin(m_transform, -36000, 36000, 1, 1, QStringLiteral(" °")), "prop.rotationY");
    m_anchorX = named(makeSpin(m_transform, -100000, 100000, 1, 1, tr(" px")), "prop.anchorX");
    m_anchorY = named(makeSpin(m_transform, -100000, 100000, 1, 1, tr(" px")), "prop.anchorY");
    m_anchorZ = named(makeSpin(m_transform, -100000, 100000, 1, 1, tr(" px")), "prop.anchorZ");
    for (QDoubleSpinBox* a : {m_anchorX, m_anchorY, m_anchorZ}) {
        a->setToolTip(tr("回転・拡大縮小の中心。オブジェクトの中心からの距離（拡大前の大きさで）"));
    }
    m_cameraExcluded = named(new QCheckBox(tr("カメラの対象外"), m_transform), "prop.cameraExcluded");
    m_cameraExcluded->setToolTip(tr("オンにすると、カメラ制御の対象レイヤーにあっても撮影されず、既定の視点で描かれます"));
    m_cameraStatus = new QLabel(m_transform);
    m_cameraStatus->setObjectName(QStringLiteral("prop.cameraStatus"));
    m_cameraStatus->setProperty("role", QStringLiteral("muted"));
    m_cameraStatus->setWordWrap(true);
    auto* reset = named(new QPushButton(tr("リセット"), m_transform), "prop.resetTransform");
    reset->setToolTip(tr("位置・拡大率・回転・透明度（拡張描画の値も）を初期値に戻します。描画方式はそのままです"));

    auto key = [this](const char* path) {
        auto* k = new KeyframeButton(m_session, m_transform);
        k->setObjectName(QStringLiteral("key.") + QString::fromLatin1(path));
        m_keys[path] = k;
        return k;
    };
    auto extended = [this](QWidget* field) {
        m_extendedRows.push_back(field);
        return field;
    };
    form->addRow(tr("描画方式"), m_renderMode);
    form->addRow(tr("合成モード"), m_blendMode);
    form->addRow(tr("トラックマット"), m_trackMatte);
    form->addRow(QString(), m_matteKeep);
    form->addRow(tr("X"), withKey(m_x, key(param::kX)));
    form->addRow(tr("Y"), withKey(m_y, key(param::kY)));
    form->addRow(tr("Z"), extended(withKey(m_z, key(param::kZ))));
    form->addRow(tr("拡大率 横"), withKey(m_scaleX, key(param::kScaleX)));
    form->addRow(tr("拡大率 縦"), withKey(m_scaleY, key(param::kScaleY)));
    form->addRow(tr("拡大率 奥行き"), extended(withKey(m_scaleZ, key(param::kScaleZ))));
    form->addRow(QString(), m_keepAspect);
    m_widthLabel = new QLabel(tr("幅"), m_transform);
    m_heightLabel = new QLabel(tr("高さ"), m_transform);
    form->addRow(m_widthLabel, m_width);
    form->addRow(m_heightLabel, m_height);
    form->addRow(tr("X回転"), extended(withKey(m_rotationX, key(param::kRotationX))));
    form->addRow(tr("Y回転"), extended(withKey(m_rotationY, key(param::kRotationY))));
    m_rotationLabel = new QLabel(tr("回転"), m_transform);
    form->addRow(m_rotationLabel, withKey(m_rotation, key(param::kRotation)));
    form->addRow(tr("アンカー X"), extended(withKey(m_anchorX, key(param::kAnchorX))));
    form->addRow(tr("アンカー Y"), extended(withKey(m_anchorY, key(param::kAnchorY))));
    form->addRow(tr("アンカー Z"), extended(withKey(m_anchorZ, key(param::kAnchorZ))));
    form->addRow(tr("不透明度"), withKey(m_opacity, key(param::kOpacity)));
    form->addRow(QString(), extended(m_cameraExcluded));
    form->addRow(QString(), extended(m_cameraStatus));
    form->addRow(QString(), reset);

    connect(m_cameraExcluded, &QCheckBox::toggled, this, [this](bool on) {
        const Clip* c = clip();
        if (!c || c->cameraExcluded == on) {
            return;
        }
        const Uuid id = c->id;
        m_session.editTimeline(on ? tr("カメラの対象外にする") : tr("カメラの対象に戻す"),
                               [&](Timeline& tl) { return edit::setCameraExcluded(tl, id, on); });
        reload();
    });

    auto commitMatte = [this] {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const auto matte = static_cast<TrackMatte>(m_trackMatte->currentData().toInt());
        const bool keep = m_matteKeep->isChecked();
        if (matte == c->trackMatte && keep == c->matteKeepSource) {
            return;
        }
        const Uuid id = c->id;
        m_session.editTimeline(tr("トラックマットの変更"),
                               [&](Timeline& tl) { return edit::setTrackMatte(tl, id, matte, keep); });
    };
    connect(m_trackMatte, &QComboBox::currentIndexChanged, this, commitMatte);
    connect(m_matteKeep, &QCheckBox::toggled, this, commitMatte);
    connect(m_blendMode, &QComboBox::currentIndexChanged, this, [this](int) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const auto mode = static_cast<BlendMode>(m_blendMode->currentData().toInt());
        if (mode == c->blendMode) {
            return;
        }
        const Uuid id = c->id;
        m_session.editTimeline(tr("合成モードの変更"), [&](Timeline& tl) { return edit::setBlendMode(tl, id, mode); });
    });
    connect(m_renderMode, &QComboBox::currentIndexChanged, this, [this](int) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const auto mode = static_cast<RenderMode>(m_renderMode->currentData().toInt());
        if (mode == c->renderMode) {
            return;
        }
        const Uuid id = c->id;
        // Not merged with other edits: every switch is its own undo step.
        m_session.editTimeline(mode == RenderMode::Extended ? tr("拡張描画に切り替え") : tr("標準描画に切り替え"),
                               [&](Timeline& tl) { return edit::setRenderMode(tl, id, mode); });
        reload();
    });
    for (auto [box, field, member] :
         {std::tuple{m_z, "z", &Transform::z}, std::tuple{m_rotationX, "rotationX", &Transform::rotationX},
          std::tuple{m_rotationY, "rotationY", &Transform::rotationY},
          std::tuple{m_anchorX, "anchorX", &Transform::anchorX}, std::tuple{m_anchorY, "anchorY", &Transform::anchorY},
          std::tuple{m_anchorZ, "anchorZ", &Transform::anchorZ}}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, field, member](double v) {
            commitTransform(field, [v, member](Transform& t) { t.*member = v; });
        });
    }
    connect(m_scaleZ, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { commitTransform("scaleZ", [v](Transform& t) { t.scaleZ = v / 100.0; }); });

    connect(m_x, &QDoubleSpinBox::valueChanged, this, [this](double v) { commitTransform("x", [v](Transform& t) { t.x = v; }); });
    connect(m_y, &QDoubleSpinBox::valueChanged, this, [this](double v) { commitTransform("y", [v](Transform& t) { t.y = v; }); });
    auto scaleTo = [this](double sx, double sy, const char* field) {
        commitTransform(field, [&](Transform& t) {
            t.scaleX = sx;
            t.scaleY = sy;
        });
    };
    connect(m_scaleX, &QDoubleSpinBox::valueChanged, this, [this, scaleTo](double v) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Transform now = currentTransform();
        const double sx = v / 100.0;
        const double sy = m_keepAspect->isChecked() ? now.scaleY * sx / now.scaleX : now.scaleY;
        scaleTo(sx, sy, "scale");
    });
    connect(m_scaleY, &QDoubleSpinBox::valueChanged, this, [this, scaleTo](double v) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Transform now = currentTransform();
        const double sy = v / 100.0;
        const double sx = m_keepAspect->isChecked() ? now.scaleX * sy / now.scaleY : now.scaleX;
        scaleTo(sx, sy, "scale");
    });
    auto sizeTo = [this, scaleTo](double px, bool horizontal) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const auto base = render::pictureBaseSize(m_session.project(), *c);
        if (!base || base->width <= 0 || base->height <= 0) {
            return;
        }
        const Transform now = currentTransform();
        const double f = horizontal ? px / base->width / now.scaleX : px / base->height / now.scaleY;
        if (m_keepAspect->isChecked()) {
            scaleTo(now.scaleX * f, now.scaleY * f, "scale");
        } else if (horizontal) {
            scaleTo(now.scaleX * f, now.scaleY, "scale");
        } else {
            scaleTo(now.scaleX, now.scaleY * f, "scale");
        }
    };
    connect(m_width, &QDoubleSpinBox::valueChanged, this, [sizeTo](double v) { sizeTo(v, true); });
    connect(m_height, &QDoubleSpinBox::valueChanged, this, [sizeTo](double v) { sizeTo(v, false); });
    connect(m_rotation, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { commitTransform("rotation", [v](Transform& t) { t.rotation = v; }); });
    connect(m_opacity, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { commitTransform("opacity", [v](Transform& t) { t.opacity = v / 100.0; }); });
    connect(reset, &QPushButton::clicked, this, [this] {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Uuid id = c->id;
        commit(tr("配置のリセット"), "transform.reset", [&](Timeline& tl) {
            for (const char* path : {param::kX, param::kY, param::kScaleX, param::kScaleY, param::kRotation,
                                     param::kOpacity, param::kZ, param::kRotationX, param::kRotationY, param::kScaleZ,
                                     param::kAnchorX, param::kAnchorY, param::kAnchorZ}) {
                if (const Clip* cur = tl.findClip(id); cur && animationOf(*cur, path)) {
                    if (auto r = edit::clearAnimation(tl, id, path, 0); !r) {
                        return r;
                    }
                }
            }
            return edit::setTransform(tl, id, Transform{});
        });
    });
}

void PropertiesPanel::buildFade(QWidget* host)
{
    m_fade = new QGroupBox(tr("フェード"), host);
    auto* form = makeForm(m_fade);
    m_fadeIn = named(makeSpin(m_fade, 0, 3600, 2, 0.1, tr(" 秒")), "prop.fadeIn");
    m_fadeOut = named(makeSpin(m_fade, 0, 3600, 2, 0.1, tr(" 秒")), "prop.fadeOut");
    form->addRow(tr("フェードイン"), m_fadeIn);
    form->addRow(tr("フェードアウト"), m_fadeOut);
    auto apply = [this](bool in, double seconds) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const auto& rate = m_session.frameRate();
        const std::int64_t frames =
            std::llround(seconds * static_cast<double>(rate.num()) / static_cast<double>(rate.den()));
        Fade f = c->fade;
        (in ? f.inFrames : f.outFrames) = frames;
        const Uuid id = c->id;
        commit(tr("フェードの変更"), in ? "fade.in" : "fade.out", [&](Timeline& tl) { return edit::setFade(tl, id, f); });
    };
    connect(m_fadeIn, &QDoubleSpinBox::valueChanged, this, [apply](double v) { apply(true, v); });
    connect(m_fadeOut, &QDoubleSpinBox::valueChanged, this, [apply](double v) { apply(false, v); });
}

void PropertiesPanel::buildAudio(QWidget* host)
{
    m_audio = new QGroupBox(tr("音声"), host);
    auto* form = makeForm(m_audio);
    m_audioEnabled = named(new QCheckBox(tr("音声を使う"), m_audio), "prop.audioEnabled");
    m_volume = named(makeSpin(m_audio, 0, 400, 0, 5, QStringLiteral(" %")), "prop.volume");
    form->addRow(QString(), m_audioEnabled);
    auto* volumeKey = new KeyframeButton(m_session, m_audio);
    volumeKey->setObjectName(QStringLiteral("key.volume"));
    m_keys[param::kVolume] = volumeKey;
    form->addRow(tr("音量"), withKey(m_volume, volumeKey));

    connect(m_audioEnabled, &QCheckBox::toggled, this, [this](bool on) {
        const auto audio = linkedAudio();
        if (!audio) {
            return;
        }
        const Uuid id = *audio;
        commit(on ? tr("音声を有効化") : tr("音声を無効化"), "audio.enabled",
               [&](Timeline& tl) { return edit::setClipEnabled(tl, id, on); });
    });
    connect(m_volume, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Uuid id = c->kind == ClipKind::Audio ? c->id : linkedAudio().value_or(Uuid());
        if (id.isNull()) {
            return;
        }
        const Clip* a = m_session.timeline().findClip(id);
        const std::int64_t local = a ? clipLocalFrame(*a, m_session.timelineController().playhead()) : 0;
        commit(tr("音量の変更"), "volume@" + std::to_string(local),
               [&](Timeline& tl) { return edit::setValueAt(tl, id, param::kVolume, local, v / 100.0); });
    });
}

void PropertiesPanel::buildText(QWidget* host)
{
    m_text = new QGroupBox(tr("テキスト"), host);
    auto* form = makeForm(m_text);
    m_textEdit = named(new QPlainTextEdit(m_text), "prop.text");
    m_textEdit->setFixedHeight(72);
    m_textEdit->setPlaceholderText(tr("表示するテキスト（改行可）"));
    m_textCommit = new QTimer(this);
    m_textCommit->setSingleShot(true);
    m_textCommit->setInterval(350); // commit after a short pause in typing
    connect(m_textEdit, &QPlainTextEdit::textChanged, m_textCommit, qOverload<>(&QTimer::start));
    connect(m_textCommit, &QTimer::timeout, this, [this] {
        const std::string text = m_textEdit->toPlainText().toStdString();
        commitText("content", [&](std::string& t, TextStyle&) { t = text; });
    });

    m_font = named(new QFontComboBox(m_text), "prop.font");
    m_fontSize = named(makeSpin(m_text, 1, 2000, 0, 2, tr(" px")), "prop.fontSize");
    m_bold = named(new QToolButton(m_text), "prop.bold");
    m_bold->setText(QStringLiteral("B"));
    m_bold->setCheckable(true);
    m_bold->setToolTip(tr("太字"));
    QFont bf = m_bold->font();
    bf.setBold(true);
    m_bold->setFont(bf);
    m_italic = named(new QToolButton(m_text), "prop.italic");
    m_italic->setText(QStringLiteral("I"));
    m_italic->setCheckable(true);
    m_italic->setToolTip(tr("斜体"));
    QFont itf = m_italic->font();
    itf.setItalic(true);
    m_italic->setFont(itf);
    m_color = named(new ColorButton(m_text), "prop.color");
    m_align = named(new QComboBox(m_text), "prop.align");
    m_align->addItem(tr("左揃え"), static_cast<int>(TextAlign::Left));
    m_align->addItem(tr("中央揃え"), static_cast<int>(TextAlign::Center));
    m_align->addItem(tr("右揃え"), static_cast<int>(TextAlign::Right));
    m_lineSpacing = named(makeSpin(m_text, 0.1, 10, 2, 0.05, tr(" 倍")), "prop.lineSpacing");
    m_letterSpacing = named(makeSpin(m_text, -1000, 1000, 1, 1, tr(" px")), "prop.letterSpacing");
    m_decoration = named(new QComboBox(m_text), "prop.decoration");
    // AviUtl's list, then the free settings.
    const std::pair<TextDecoration, QString> decorations[] = {
        {TextDecoration::Plain, tr("標準文字")},          {TextDecoration::Shadow, tr("影付き文字")},
        {TextDecoration::ShadowLight, tr("影付き文字(薄)")}, {TextDecoration::Outline, tr("縁取り文字")},
        {TextDecoration::OutlineThin, tr("縁取り文字(細)")}, {TextDecoration::OutlineOnly, tr("縁のみ")},
        {TextDecoration::OutlineOnlyThin, tr("縁のみ(細)")}, {TextDecoration::Custom, tr("カスタム（下の設定）")},
    };
    for (const auto& [d, name] : decorations) {
        m_decoration->addItem(name, static_cast<int>(d));
    }
    m_decoration->setToolTip(tr("文字の装飾。縁・影の太さは文字の大きさに合わせて決まり、色は「影・縁色」を使います。\n"
                                "カスタムにすると、縁取り・影の値を自由に変えられます"));
    m_fill = named(new QCheckBox(tr("文字を塗る"), m_text), "prop.fill");
    m_fill->setToolTip(tr("オフにすると縁だけが描かれます（カスタムのとき）"));
    m_outline = named(new QCheckBox(tr("縁取り"), m_text), "prop.outline");
    m_outlineColor = named(new ColorButton(m_text), "prop.outlineColor");
    m_outlineWidth = named(makeSpin(m_text, 0, 200, 1, 1, tr(" px")), "prop.outlineWidth");
    m_shadow = named(new QCheckBox(tr("影"), m_text), "prop.shadow");
    m_shadowColor = named(new ColorButton(m_text), "prop.shadowColor");
    m_shadowX = named(makeSpin(m_text, -1000, 1000, 1, 1, QStringLiteral(" x")), "prop.shadowX");
    m_shadowY = named(makeSpin(m_text, -1000, 1000, 1, 1, QStringLiteral(" y")), "prop.shadowY");
    m_shadowBlur = named(makeSpin(m_text, 0, 200, 1, 1, tr(" ぼかし")), "prop.shadowBlur");
    m_background = named(new QCheckBox(tr("背景"), m_text), "prop.background");
    m_autoScroll = named(new QCheckBox(tr("自動スクロール"), m_text), "prop.autoScroll");
    m_autoScroll->setToolTip(tr("オブジェクトの長さの間に、文字が画面の下から上へ流れます（エンドロール）。\n"
                                "位置（Y）はスクロールの中心になります"));
    m_backgroundColor = named(new ColorButton(m_text), "prop.backgroundColor");
    m_backgroundPadding = named(makeSpin(m_text, 0, 1000, 0, 2, tr(" px 余白")), "prop.backgroundPadding");

    form->addRow(m_textEdit);
    form->addRow(tr("フォント"), m_font);
    form->addRow(tr("サイズ"), row(m_text, {m_fontSize, m_bold, m_italic}));
    form->addRow(tr("色"), row(m_text, {m_color, m_align}));
    form->addRow(tr("行間"), m_lineSpacing);
    form->addRow(tr("字間"), m_letterSpacing);
    form->addRow(tr("装飾"), m_decoration);
    form->addRow(m_outline, row(m_text, {m_outlineColor, m_outlineWidth}));
    form->addRow(m_shadow, row(m_text, {m_shadowColor, m_shadowBlur}));
    form->addRow(QString(), row(m_text, {m_shadowX, m_shadowY}));
    form->addRow(m_background, row(m_text, {m_backgroundColor, m_backgroundPadding}));
    form->addRow(QString(), m_fill);
    form->addRow(QString(), m_autoScroll);

    auto styleNum = [this](QDoubleSpinBox* box, const char* field, double TextStyle::*member) {
        connect(box, &QDoubleSpinBox::valueChanged, this,
                [this, field, member](double v) { commitText(field, [&](std::string&, TextStyle& s) { s.*member = v; }); });
    };
    styleNum(m_fontSize, "fontSize", &TextStyle::fontSize);
    styleNum(m_lineSpacing, "lineSpacing", &TextStyle::lineSpacing);
    styleNum(m_letterSpacing, "letterSpacing", &TextStyle::letterSpacing);
    styleNum(m_outlineWidth, "outlineWidth", &TextStyle::outlineWidth);
    styleNum(m_shadowX, "shadowX", &TextStyle::shadowOffsetX);
    styleNum(m_shadowY, "shadowY", &TextStyle::shadowOffsetY);
    styleNum(m_shadowBlur, "shadowBlur", &TextStyle::shadowBlur);
    styleNum(m_backgroundPadding, "backgroundPadding", &TextStyle::backgroundPadding);

    auto styleBool = [this](QAbstractButton* b, const char* field, bool TextStyle::*member) {
        connect(b, &QAbstractButton::toggled, this,
                [this, field, member](bool v) { commitText(field, [&](std::string&, TextStyle& s) { s.*member = v; }); });
    };
    styleBool(m_bold, "bold", &TextStyle::bold);
    styleBool(m_italic, "italic", &TextStyle::italic);
    styleBool(m_outline, "outline", &TextStyle::outline);
    styleBool(m_shadow, "shadow", &TextStyle::shadow);
    styleBool(m_background, "background", &TextStyle::background);
    styleBool(m_autoScroll, "autoScroll", &TextStyle::autoScroll);
    styleBool(m_fill, "fill", &TextStyle::fill);
    connect(m_decoration, &QComboBox::currentIndexChanged, this, [this] {
        const auto d = static_cast<TextDecoration>(m_decoration->currentData().toInt());
        commitText("decoration", [&](std::string&, TextStyle& s) {
            if (d == TextDecoration::Custom) {
                s = resolvedTextStyle(s); // keeps the look, now with free values
            }
            s.decoration = d;
        });
    });

    auto styleColor = [this](ColorButton* b, const char* field, std::uint32_t TextStyle::*member) {
        connect(b, &ColorButton::colorChanged, this,
                [this, field, member](quint32 v) { commitText(field, [&](std::string&, TextStyle& s) { s.*member = v; }); });
    };
    styleColor(m_color, "color", &TextStyle::color);
    styleColor(m_outlineColor, "outlineColor", &TextStyle::outlineColor);
    styleColor(m_shadowColor, "shadowColor", &TextStyle::shadowColor);
    styleColor(m_backgroundColor, "backgroundColor", &TextStyle::backgroundColor);

    connect(m_font, &QFontComboBox::currentFontChanged, this, [this](const QFont& f) {
        const std::string family = f.family().toStdString();
        commitText("font", [&](std::string&, TextStyle& s) { s.fontFamily = family; });
    });
    connect(m_align, &QComboBox::currentIndexChanged, this, [this] {
        const auto a = static_cast<TextAlign>(m_align->currentData().toInt());
        commitText("align", [&](std::string&, TextStyle& s) { s.align = a; });
    });
}

// ---- reload --------------------------------------------------------------------------------------

void PropertiesPanel::reload()
{
    const Timeline& tl = m_session.timeline();
    const auto& sel = m_session.timelineController().selection();

    // A linked group (video + its audio) is shown as its visual part.
    std::optional<Uuid> primary;
    if (!sel.empty()) {
        const auto group = withLinkedClips(tl, {sel.front()});
        const bool oneGroup = group.size() == sel.size();
        if (oneGroup) {
            primary = sel.front();
            for (const auto& id : sel) {
                if (const Clip* c = tl.findClip(id); c && c->kind != ClipKind::Audio) {
                    primary = id;
                    break;
                }
            }
        }
    }
    if (sel.empty()) {
        m_clip.reset();
        m_pages->setCurrentIndex(0);
        return;
    }
    if (!primary) {
        m_clip.reset();
        m_multiLabel->setText(tr("%1 個のクリップを選択中\n（複数の同時編集は今後対応予定）").arg(sel.size()));
        m_pages->setCurrentIndex(1);
        return;
    }
    m_clip = primary;
    const Clip* c = clip();
    const auto loc = tl.locate(*primary);
    if (!c || !loc) {
        m_pages->setCurrentIndex(0);
        return;
    }
    m_pages->setCurrentIndex(2);
    const Track& track = tl.tracks[loc->track];
    const FrameRate& rate = m_session.frameRate();
    const bool visual = isVisual(c->kind);
    const bool isText = c->kind == ClipKind::Text;

    const char* kinds[] = {"動画", "音声", "画像", "テキスト", "カメラ制御", "カスタムオブジェクト", "Nullオブジェクト"};
    m_title->setText(fromUtf8(isText ? (c->text.empty() ? std::string("テキスト") : c->text.substr(0, 60)) : c->name)
                         .replace(QLatin1Char('\n'), QLatin1Char(' ')));
    m_subtitle->setText(tr("%1 · %2").arg(tr(kinds[static_cast<int>(c->kind)]), fromUtf8(track.name)));
    m_lockNote->setVisible(track.locked);
    for (QGroupBox* g : {m_timing, static_cast<QGroupBox*>(m_camera), static_cast<QGroupBox*>(m_custom), m_transform,
                         static_cast<QGroupBox*>(m_link), m_fade, m_audio, m_text}) {
        g->setEnabled(!track.locked);
    }
    m_camera->showClip(c->kind == ClipKind::Camera ? std::optional<Uuid>(c->id) : std::nullopt);
    m_custom->showClip(c->kind == ClipKind::Custom ? std::optional<Uuid>(c->id) : std::nullopt);
    m_link->showClip(c->id);
    m_fade->setVisible(c->kind != ClipKind::Camera && c->kind != ClipKind::Null);

    // Timing
    {
        const QSignalBlocker b1(m_start), b2(m_length);
        m_start->setValue(static_cast<int>(c->start));
        m_length->setValue(static_cast<int>(c->duration));
        m_timingInfo->setText(tr("%1 〜 %2\n長さ %3").arg(tc(c->start, rate), tc(c->end(), rate), tc(c->duration, rate)));
    }

    // Keyframe buttons follow the shown clip.
    for (auto& [path, key] : m_keys) {
        key->setTarget(visual && path != param::kVolume ? std::optional<Uuid>(c->id) : std::nullopt, path);
    }

    // Transform
    m_transform->setVisible(visual);
    if (visual) {
        const Transform t = currentTransform();
        setQuietly(m_x, t.x);
        setQuietly(m_y, t.y);
        setQuietly(m_scaleX, t.scaleX * 100.0);
        setQuietly(m_scaleY, t.scaleY * 100.0);
        setQuietly(m_rotation, t.rotation);
        setQuietly(m_opacity, t.opacity * 100.0);
        const bool ext = c->renderMode == RenderMode::Extended;
        {
            const QSignalBlocker b(m_renderMode);
            m_renderMode->setCurrentIndex(m_renderMode->findData(static_cast<int>(c->renderMode)));
        }
        {
            const QSignalBlocker b(m_blendMode);
            m_blendMode->setCurrentIndex(m_blendMode->findData(static_cast<int>(c->blendMode)));
        }
        {
            const QSignalBlocker b1(m_trackMatte), b2(m_matteKeep);
            m_trackMatte->setCurrentIndex(m_trackMatte->findData(static_cast<int>(c->trackMatte)));
            m_matteKeep->setChecked(c->matteKeepSource);
            m_matteKeep->setEnabled(c->trackMatte != TrackMatte::None);
        }
        if (auto* form = qobject_cast<QFormLayout*>(m_transform->layout())) {
            for (QWidget* w : m_extendedRows) {
                form->setRowVisible(w, ext);
            }
        }
        m_rotationLabel->setText(ext ? tr("Z回転") : tr("回転"));
        {
            const QSignalBlocker b(m_cameraExcluded);
            m_cameraExcluded->setChecked(c->cameraExcluded);
        }
        if (ext) {
            // The same rules as the renderer, at the playhead.
            const std::int64_t playhead = m_session.timelineController().playhead();
            const CameraAssignment a = cameraAt(tl, playhead);
            const Clip* cam = a.camera ? tl.findClip(*a.camera) : nullptr;
            const bool inside = playhead >= c->start && playhead < c->end();
            QString status;
            switch (cameraTargetOf(tl, a, loc->track, *c)) {
            case CameraTarget::Filmed: status = tr("カメラ「%1」（レイヤー %2）で撮影されています").arg(fromUtf8(cam->name)).arg(a.cameraLayer); break;
            case CameraTarget::NoCamera: status = tr("この時刻にカメラ制御はありません（既定の視点）"); break;
            case CameraTarget::Excluded: status = tr("カメラの対象外です（既定の視点）"); break;
            case CameraTarget::AboveCamera: status = tr("カメラ制御より上のレイヤーです（既定の視点）"); break;
            case CameraTarget::OutsideRange:
                status = tr("カメラの対象レイヤー（%1〜%2）の外です（既定の視点）").arg(a.firstLayer).arg(a.lastLayer);
                break;
            case CameraTarget::Standard:
            case CameraTarget::NotVisual: break;
            }
            m_cameraStatus->setText(inside ? status : tr("再生位置がこのオブジェクトの時間の外です"));
        }
        setQuietly(m_z, t.z);
        setQuietly(m_scaleZ, t.scaleZ * 100.0);
        setQuietly(m_rotationX, t.rotationX);
        setQuietly(m_rotationY, t.rotationY);
        setQuietly(m_anchorX, t.anchorX);
        setQuietly(m_anchorY, t.anchorY);
        setQuietly(m_anchorZ, t.anchorZ);
        const auto base = render::pictureBaseSize(m_session.project(), *c);
        for (QWidget* w : {static_cast<QWidget*>(m_width), static_cast<QWidget*>(m_height),
                           static_cast<QWidget*>(m_widthLabel), static_cast<QWidget*>(m_heightLabel)}) {
            w->setVisible(base.has_value());
        }
        if (base) {
            setQuietly(m_width, std::round(base->width * t.scaleX));
            setQuietly(m_height, std::round(base->height * t.scaleY));
        }
    }

    // Fades (visual: opacity, audio: volume — applied from Phase 6)
    {
        const double fps = rate.rational().toDouble();
        setQuietly(m_fadeIn, static_cast<double>(c->fade.inFrames) / fps);
        setQuietly(m_fadeOut, static_cast<double>(c->fade.outFrames) / fps);
    }

    // Audio
    const auto audio = linkedAudio();
    const bool hasAudio = c->kind == ClipKind::Audio || audio.has_value();
    m_audio->setVisible(hasAudio);
    if (hasAudio) {
        const Clip* a = c->kind == ClipKind::Audio ? c : tl.findClip(*audio);
        const QSignalBlocker block(m_audioEnabled);
        m_audioEnabled->setVisible(c->kind != ClipKind::Audio);
        m_audioEnabled->setChecked(a->enabled);
        setQuietly(m_volume, volumeAt(*a, static_cast<double>(clipLocalFrame(*a, m_session.timelineController().playhead()))) * 100.0);
        m_keys[param::kVolume]->setTarget(a->id, param::kVolume);
    }

    // Text
    m_text->setVisible(isText);
    if (isText) {
        // Presets: show the values they draw with; only 影・縁色 stays editable.
        const TextStyle s = resolvedTextStyle(c->textStyle);
        const bool custom = s.decoration == TextDecoration::Custom;
        {
            const QSignalBlocker b(m_decoration);
            m_decoration->setCurrentIndex(m_decoration->findData(static_cast<int>(s.decoration)));
        }
        for (QWidget* w : std::initializer_list<QWidget*>{m_outline, m_outlineWidth, m_shadow, m_shadowColor, m_shadowX,
                                                          m_shadowY, m_shadowBlur, m_fill}) {
            w->setEnabled(custom);
        }
        m_outlineColor->setToolTip(custom ? tr("縁の色") : tr("影・縁色（装飾の色）"));
        if (!m_textEdit->hasFocus() && m_textEdit->toPlainText() != fromUtf8(c->text)) {
            const QSignalBlocker block(m_textEdit);
            m_textEdit->setPlainText(fromUtf8(c->text));
        }
        {
            const QSignalBlocker b(m_font);
            m_font->setCurrentFont(QFont(fromUtf8(s.fontFamily)));
        }
        setQuietly(m_fontSize, s.fontSize);
        setQuietly(m_lineSpacing, s.lineSpacing);
        setQuietly(m_letterSpacing, s.letterSpacing);
        setQuietly(m_outlineWidth, s.outlineWidth);
        setQuietly(m_shadowX, s.shadowOffsetX);
        setQuietly(m_shadowY, s.shadowOffsetY);
        setQuietly(m_shadowBlur, s.shadowBlur);
        setQuietly(m_backgroundPadding, s.backgroundPadding);
        for (auto [button, value] : {std::pair{static_cast<QAbstractButton*>(m_bold), s.bold},
                                     {m_italic, s.italic},
                                     {m_outline, s.outline},
                                     {m_shadow, s.shadow},
                                     {m_background, s.background},
                                     {m_autoScroll, s.autoScroll},
                                     {m_fill, s.fill}}) {
            const QSignalBlocker b(button);
            button->setChecked(value);
        }
        m_color->setColor(s.color);
        m_outlineColor->setColor(s.outlineColor);
        m_shadowColor->setColor(s.shadowColor);
        m_backgroundColor->setColor(s.backgroundColor);
        const QSignalBlocker b(m_align);
        m_align->setCurrentIndex(m_align->findData(static_cast<int>(s.align)));
    }
}

} // namespace destiny::ui
