#include "PropertiesPanel.h"

#include "AppSession.h"
#include "PropertyWidgets.h"
#include "keyframes/KeyframeButton.h"
#include "media/Paths.h"
#include "panels/EmptyState.h"
#include "timeline/TimelineController.h"

#include "destiny/core/Timecode.h"
#include "destiny/model/Animate.h"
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
    buildTransform(host);
    buildFade(host);
    buildAudio(host);
    buildText(host);
    for (QGroupBox* g : {m_timing, m_transform, m_fade, m_audio, m_text}) {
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
    auto* reset = named(new QPushButton(tr("リセット"), m_transform), "prop.resetTransform");
    reset->setToolTip(tr("位置・拡大率・回転・透明度を初期値に戻します"));

    auto key = [this](const char* path) {
        auto* k = new KeyframeButton(m_session, m_transform);
        k->setObjectName(QStringLiteral("key.") + QString::fromLatin1(path));
        m_keys[path] = k;
        return k;
    };
    // Position: X and Y side by side with ONE keyframe button (they are keyed
    // together, like After Effects' Position).
    {
        auto* pos = new QWidget(m_transform);
        auto* l = new QHBoxLayout(pos);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(4);
        auto* xLabel = new QLabel(QStringLiteral("X"), pos);
        auto* yLabel = new QLabel(QStringLiteral("Y"), pos);
        xLabel->setProperty("role", QStringLiteral("muted"));
        yLabel->setProperty("role", QStringLiteral("muted"));
        m_x->setParent(pos);
        m_y->setParent(pos);
        l->addWidget(xLabel);
        l->addWidget(m_x, 1);
        l->addSpacing(4);
        l->addWidget(yLabel);
        l->addWidget(m_y, 1);
        l->addWidget(key(param::kX));
        form->addRow(tr("位置"), pos);
    }

    // Point-to-point motion (AviUtl: 始点/終点 and 移動方法; AE: motion path).
    m_createMove = named(new QPushButton(tr("移動を作成"), m_transform), "prop.createMove");
    m_createMove->setToolTip(tr("今の位置を始点と終点にして、再生ヘッドを終点へ移します。\n"
                                "あとはプレビューでオブジェクトをドラッグすると、移動先が決まります"));
    m_interp = named(new QComboBox(m_transform), "prop.interp");
    for (const Interpolation interp : kAllInterpolations) {
        m_interp->addItem(interpolationLabel(interp), static_cast<int>(interp));
    }
    m_interp->setToolTip(tr("再生ヘッドがある区間（キーフレームから次のキーフレームまで）の動き方"));
    m_keyPrev = named(new QToolButton(m_transform), "prop.keyPrev");
    m_keyNext = named(new QToolButton(m_transform), "prop.keyNext");
    m_keyPrev->setText(QStringLiteral("◀"));
    m_keyNext->setText(QStringLiteral("▶"));
    m_keyPrev->setToolTip(tr("前のキーフレームへ (J)"));
    m_keyNext->setToolTip(tr("次のキーフレームへ (K)"));
    m_keyPrev->setAutoRaise(true);
    m_keyNext->setAutoRaise(true);
    {
        auto* motion = new QWidget(m_transform);
        auto* l = new QHBoxLayout(motion);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(4);
        l->addWidget(m_interp, 1);
        l->addWidget(m_createMove);
        l->addWidget(m_keyPrev);
        l->addWidget(m_keyNext);
        form->addRow(tr("移動方法"), motion);
    }
    m_motionHint = new QLabel(m_transform);
    m_motionHint->setProperty("role", QStringLiteral("muted"));
    m_motionHint->setWordWrap(true);
    form->addRow(QString(), m_motionHint);

    connect(m_createMove, &QPushButton::clicked, this, [this] {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        const Uuid id = c->id;
        const std::int64_t local = localFrame();
        const std::int64_t endFrame = c->start + c->duration - 1;
        const auto interp = static_cast<Interpolation>(m_interp->currentData().toInt());
        const auto r = m_session.editTimeline(
            tr("移動の作成"), [&](Timeline& tl) { return edit::createMove(tl, id, local, interp); });
        if (r.ok) {
            // The end point is edited next: dragging the object now sets where it goes.
            m_session.timelineController().setPlayhead(endFrame);
            emit m_session.statusMessage(
                tr("終点に移動しました。プレビューでオブジェクトをドラッグして、移動先を決めてください"), 6000);
        }
        reload();
    });
    connect(m_interp, &QComboBox::activated, this, [this](int index) {
        const Clip* c = clip();
        if (!c || !animationOf(*c, param::kX)) {
            return;
        }
        const Uuid id = c->id;
        const std::int64_t local = localFrame();
        const auto interp = static_cast<Interpolation>(m_interp->itemData(index).toInt());
        commit(tr("移動方法の変更"), "transform.interp@" + std::to_string(local),
               [&](Timeline& tl) { return edit::setSegmentInterpolation(tl, id, param::kX, local, interp); });
    });
    auto jump = [this](bool forward) {
        const Clip* c = clip();
        if (!c) {
            return;
        }
        auto& tc = m_session.timelineController();
        if (const auto f = adjacentKeyframe(*c, tc.playhead(), forward)) {
            tc.setPlayhead(*f);
        }
    };
    connect(m_keyPrev, &QToolButton::clicked, this, [jump] { jump(false); });
    connect(m_keyNext, &QToolButton::clicked, this, [jump] { jump(true); });
    form->addRow(tr("拡大率 横"), withKey(m_scaleX, key(param::kScaleX)));
    form->addRow(tr("拡大率 縦"), withKey(m_scaleY, key(param::kScaleY)));
    form->addRow(QString(), m_keepAspect);
    m_widthLabel = new QLabel(tr("幅"), m_transform);
    m_heightLabel = new QLabel(tr("高さ"), m_transform);
    form->addRow(m_widthLabel, m_width);
    form->addRow(m_heightLabel, m_height);
    form->addRow(tr("回転"), withKey(m_rotation, key(param::kRotation)));
    form->addRow(tr("不透明度"), withKey(m_opacity, key(param::kOpacity)));
    form->addRow(QString(), reset);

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
                                     param::kOpacity}) {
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

void PropertiesPanel::reloadMotion(const Clip& c)
{
    const Animation* pos = animationOf(c, param::kX);
    const std::int64_t local = localFrame();
    const auto playhead = m_session.timelineController().playhead();
    m_createMove->setVisible(pos == nullptr);
    m_createMove->setEnabled(c.duration > 1);
    m_interp->setEnabled(pos != nullptr || c.duration > 1);
    {
        const QSignalBlocker block(m_interp);
        if (pos) {
            if (const auto seg = segmentStart(*pos, local)) {
                const int index = m_interp->findData(static_cast<int>(pos->find(*seg)->interp));
                if (index >= 0) {
                    m_interp->setCurrentIndex(index);
                }
            }
        }
    }
    m_keyPrev->setEnabled(adjacentKeyframe(c, playhead, false).has_value());
    m_keyNext->setEnabled(adjacentKeyframe(c, playhead, true).has_value());
    if (!pos) {
        m_interp->setToolTip(tr("「移動を作成」で使う動き方"));
        m_motionHint->setText(tr("「移動を作成」で始点と終点ができます。ドラッグで終点を決めます"));
        return;
    }
    m_interp->setToolTip(tr("再生ヘッドがある区間（キーフレームから次のキーフレームまで）の動き方"));
    const auto frames = positionKeyFrames(c);
    const bool onKey = pos->find(local) != nullptr;
    m_motionHint->setText(
        onKey ? tr("位置のキーフレーム %1 個。プレビューでドラッグすると、この点が動きます").arg(static_cast<qlonglong>(frames.size()))
              : tr("位置のキーフレーム %1 個。ここでドラッグすると中間点が増えます。"
                   "プレビューの点（緑＝始点、赤＝終点）は直接ドラッグできます")
                    .arg(static_cast<qlonglong>(frames.size())));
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
    m_outline = named(new QCheckBox(tr("縁取り"), m_text), "prop.outline");
    m_outlineColor = named(new ColorButton(m_text), "prop.outlineColor");
    m_outlineWidth = named(makeSpin(m_text, 0, 200, 1, 1, tr(" px")), "prop.outlineWidth");
    m_shadow = named(new QCheckBox(tr("影"), m_text), "prop.shadow");
    m_shadowColor = named(new ColorButton(m_text), "prop.shadowColor");
    m_shadowX = named(makeSpin(m_text, -1000, 1000, 1, 1, QStringLiteral(" x")), "prop.shadowX");
    m_shadowY = named(makeSpin(m_text, -1000, 1000, 1, 1, QStringLiteral(" y")), "prop.shadowY");
    m_shadowBlur = named(makeSpin(m_text, 0, 200, 1, 1, tr(" ぼかし")), "prop.shadowBlur");
    m_background = named(new QCheckBox(tr("背景"), m_text), "prop.background");
    m_backgroundColor = named(new ColorButton(m_text), "prop.backgroundColor");
    m_backgroundPadding = named(makeSpin(m_text, 0, 1000, 0, 2, tr(" px 余白")), "prop.backgroundPadding");

    form->addRow(m_textEdit);
    form->addRow(tr("フォント"), m_font);
    form->addRow(tr("サイズ"), row(m_text, {m_fontSize, m_bold, m_italic}));
    form->addRow(tr("色"), row(m_text, {m_color, m_align}));
    form->addRow(tr("行間"), m_lineSpacing);
    form->addRow(tr("字間"), m_letterSpacing);
    form->addRow(m_outline, row(m_text, {m_outlineColor, m_outlineWidth}));
    form->addRow(m_shadow, row(m_text, {m_shadowColor, m_shadowBlur}));
    form->addRow(QString(), row(m_text, {m_shadowX, m_shadowY}));
    form->addRow(m_background, row(m_text, {m_backgroundColor, m_backgroundPadding}));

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
    const bool visual = c->kind != ClipKind::Audio;
    const bool isText = c->kind == ClipKind::Text;

    const char* kinds[] = {"動画", "音声", "画像", "テキスト"};
    m_title->setText(fromUtf8(isText ? (c->text.empty() ? std::string("テキスト") : c->text.substr(0, 60)) : c->name)
                         .replace(QLatin1Char('\n'), QLatin1Char(' ')));
    m_subtitle->setText(tr("%1 · %2").arg(tr(kinds[static_cast<int>(c->kind)]), fromUtf8(track.name)));
    m_lockNote->setVisible(track.locked);
    for (QGroupBox* g : {m_timing, m_transform, m_fade, m_audio, m_text}) {
        g->setEnabled(!track.locked);
    }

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
        const auto base = render::pictureBaseSize(m_session.project(), *c);
        for (QWidget* w : {static_cast<QWidget*>(m_width), static_cast<QWidget*>(m_height),
                           static_cast<QWidget*>(m_widthLabel), static_cast<QWidget*>(m_heightLabel)}) {
            w->setVisible(base.has_value());
        }
        if (base) {
            setQuietly(m_width, std::round(base->width * t.scaleX));
            setQuietly(m_height, std::round(base->height * t.scaleY));
        }
        reloadMotion(*c);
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
        const TextStyle& s = c->textStyle;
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
                                     {m_background, s.background}}) {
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
