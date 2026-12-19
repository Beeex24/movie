// Camera phase 3: camera control objects in the UI — adding, properties,
// undo, rendering, preview moves under a turned camera, saving.

#include "AppSession.h"
#include "keyframes/BezierDialog.h"
#include "keyframes/KeyframeButton.h"
#include "preview/FrameRenderer.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/CameraTargets.h"
#include "destiny/model/TimelineEdit.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QWidget>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
using Catch::Approx;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

const model::Clip& clipOn(AppSession& s, std::size_t track)
{
    return s.timeline().tracks[track].clips.front();
}

/// Text on track 1 in extended drawing, camera on track 0.
void cameraScene(AppSession& s)
{
    auto& tc = s.timelineController();
    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 0));
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    const auto text = clipOn(s, 1).id;
    REQUIRE(s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        return model::edit::setRenderMode(tl, text, model::RenderMode::Extended);
    }));
}

bool setCamera(AppSession& s, const model::CameraSettings& c)
{
    const auto id = clipOn(s, 0).id;
    return s.editTimeline(QStringLiteral("cam"), [&](model::Timeline& tl) { return model::edit::setCamera(tl, id, c); })
        .ok;
}

} // namespace

TEST_CASE("camera object: added from the timeline, edited in the properties", "[camera][camera-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(380, 1200);
    panel.show();
    auto& tc = s.timelineController();
    const auto steps = s.history().size();
    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 15));
    CHECK(s.history().size() == steps + 1);
    const model::Clip& cam = clipOn(s, 0);
    CHECK(cam.kind == model::ClipKind::Camera);
    CHECK(cam.start == 15);
    CHECK(cam.camera == model::CameraSettings{});
    REQUIRE(panel.shownClip() == cam.id);

    auto* group = panel.findChild<QGroupBox*>(QStringLiteral("prop.cameraGroup"));
    REQUIRE(group);
    CHECK(group->isVisibleTo(&panel));
    CHECK_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("prop.x"))->isVisibleTo(&panel)); // no placement
    CHECK_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("prop.fadeIn"))->isVisibleTo(&panel));
    auto spin = [&](const char* name) {
        auto* w = panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
        REQUIRE(w);
        return w;
    };
    CHECK(spin("camera.z")->value() == -1024.0);
    CHECK(std::abs(spin("camera.fieldOfView")->value() - 86.3) < 0.06); // 1920 wide, focal 1024

    spin("camera.x")->setValue(250);
    spin("camera.x")->setValue(300); // same field again: one step
    spin("camera.rotationY")->setValue(-20);
    spin("camera.zoom")->setValue(150);
    CHECK(clipOn(s, 0).camera.x == 300.0);
    CHECK(clipOn(s, 0).camera.rotationY == -20.0);
    CHECK(clipOn(s, 0).camera.zoom == 1.5);
    // The angle of view sets the focal length: 90° across 1920 px = 960 px.
    spin("camera.fieldOfView")->setValue(90);
    CHECK(std::abs(clipOn(s, 0).camera.focalLength - 960.0) < 1e-6);
    CHECK(spin("camera.focalLength")->value() == 960.0);
    // Out of range values are refused and the shown value restored.
    spin("camera.focalLength")->setValue(0.5); // clamped by the box to its minimum (1)
    CHECK(clipOn(s, 0).camera.focalLength == 1.0);

    // The target: rotation X/Y rows give way to the target rows.
    auto* useTarget = panel.findChild<QCheckBox*>(QStringLiteral("camera.useTarget"));
    REQUIRE(useTarget);
    CHECK_FALSE(spin("camera.targetX")->isVisibleTo(&panel));
    useTarget->setChecked(true);
    CHECK(clipOn(s, 0).camera.useTarget);
    CHECK(spin("camera.targetX")->isVisibleTo(&panel));
    CHECK_FALSE(spin("camera.rotationX")->isVisibleTo(&panel));
    spin("camera.targetZ")->setValue(500);
    CHECK(clipOn(s, 0).camera.targetZ == 500.0);

    // Undo goes back field by field.
    s.undo();
    CHECK(clipOn(s, 0).camera.targetZ == 0.0);
    CHECK(spin("camera.targetZ")->value() == 0.0);
    s.undo();
    CHECK_FALSE(clipOn(s, 0).camera.useTarget);
    CHECK_FALSE(useTarget->isChecked());
    while (s.history().size() > steps && s.history().canUndo()) {
        s.undo();
        if (s.timeline().tracks[0].clips.empty()) {
            break;
        }
    }
    CHECK(s.timeline().tracks[0].clips.empty()); // adding the camera is undone too
    s.redo();
    CHECK(clipOn(s, 0).kind == model::ClipKind::Camera);
}

TEST_CASE("camera object: rendering, preview moves and saving", "[camera][camera-ui]")
{
    AppSession s;
    cameraScene(s);
    FrameRenderer renderer;
    auto renderNow = [&](LayerBoxes* boxes = nullptr) {
        return renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), {}, boxes);
    };
    LayerBoxes boxes;
    const RgbaImage atDefault = renderNow(&boxes);
    REQUIRE(boxes.size() == 1); // the camera has no box
    const double centreDefault = (boxes[0].quad[0] + boxes[0].quad[4]) / 2;

    // Camera 200 px to the right: the text appears 100 canvas px further left (1/4 preview... 480/1920 x 200 = 50).
    model::CameraSettings c;
    c.x = 200;
    REQUIRE(setCamera(s, c));
    boxes.clear();
    renderNow(&boxes);
    REQUIRE(boxes.size() == 1);
    CHECK(std::abs((boxes[0].quad[0] + boxes[0].quad[4]) / 2 - (centreDefault - 50)) < 0.5);
    // Switched off: as without a camera.
    REQUIRE(s.editTimeline(QStringLiteral("off"), [&](model::Timeline& tl) {
        tl.tracks[0].clips[0].enabled = false;
        return model::EditResult::success();
    }));
    const bool same = renderNow().pixels == atDefault.pixels;
    CHECK(same);
    REQUIRE(s.editTimeline(QStringLiteral("on"), [&](model::Timeline& tl) {
        tl.tracks[0].clips[0].enabled = true;
        return model::EditResult::success();
    }));

    // A camera at the left looking right (+X): the text, turned to face it, is moved along the
    // camera's screen axes by a preview drag — right on screen is -Z in the world.
    c = model::CameraSettings{};
    c.x = -1024;
    c.z = 0;
    c.rotationY = 90;
    REQUIRE(setCamera(s, c));
    const auto text = clipOn(s, 1).id;
    model::Transform t;
    t.rotationY = 90;
    REQUIRE(s.editTimeline(QStringLiteral("face"), [&](model::Timeline& tl) {
        return model::edit::setTransform(tl, text, t);
    }));

    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4);
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286);
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    s.timelineController().setPlayhead(1);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 1 && presenter.currentBoxes().size() == 1; }));
    const LayerBox box = presenter.currentBoxes().front();
    CHECK(box.projected);
    CHECK(std::abs(box.screenRight[2] + 1.0) < 1e-9); // screen right = world -Z
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF centre = map.map(QPointF((box.quad[0] + box.quad[4]) / 2, (box.quad[1] + box.quad[5]) / 2));
    REQUIRE(interaction.press(centre, Qt::NoModifier));
    interaction.move(centre + QPointF(20, 0), Qt::NoModifier);
    interaction.release();
    const model::Transform moved = clipOn(s, 1).transform;
    CHECK(moved.x == 0.0);
    CHECK(moved.z == -80.0); // 20 canvas px x 4 (preview 1/4) at depth scale 1
    CHECK(moved.y == 0.0);

    // Save and reopen: the camera and its settings are kept.
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("camera.destiny"));
    REQUIRE(s.saveProject(file).isEmpty());
    AppSession reopened;
    REQUIRE(reopened.openProject(file).isEmpty());
    const model::Clip& camera = clipOn(reopened, 0);
    CHECK(camera.kind == model::ClipKind::Camera);
    CHECK(camera.camera == c);
}

TEST_CASE("target layers and exclusion in the properties", "[camera][camera-ui][phase4]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(380, 1400);
    panel.show();
    cameraScene(s); // camera on layer 1, extended text on layer 2
    auto& tc = s.timelineController();
    tc.setPlayhead(5);
    const auto camId = clipOn(s, 0).id;
    const auto textId = clipOn(s, 1).id;

    // The object says which camera films it.
    tc.select({textId});
    auto* status = panel.findChild<QLabel*>(QStringLiteral("prop.cameraStatus"));
    REQUIRE(status);
    CHECK(status->isVisibleTo(&panel));
    CHECK(status->text().contains(QStringLiteral("撮影されています")));
    auto* excluded = panel.findChild<QCheckBox*>(QStringLiteral("prop.cameraExcluded"));
    REQUIRE(excluded);
    excluded->setChecked(true);
    CHECK(clipOn(s, 1).cameraExcluded);
    CHECK(status->text().contains(QStringLiteral("対象外")));
    CHECK(model::filmedClips(s.timeline(), 5).empty());
    s.undo();
    CHECK_FALSE(clipOn(s, 1).cameraExcluded);
    CHECK_FALSE(excluded->isChecked());
    CHECK(model::filmedClips(s.timeline(), 5) == std::vector<model::ClipId>{textId});

    // The camera says what it films; the target layer count limits it.
    tc.select({camId});
    auto* layers = panel.findChild<QSpinBox*>(QStringLiteral("camera.targetLayers"));
    REQUIRE(layers);
    CHECK(layers->value() == 0);
    CHECK(layers->text() == QStringLiteral("下のすべて"));
    auto* note = [&] {
        for (auto* l : panel.findChildren<QLabel*>()) {
            if (l->text().contains(QStringLiteral("レイヤー 2〜2"))) {
                return l;
            }
        }
        return static_cast<QLabel*>(nullptr);
    }();
    REQUIRE(note);
    CHECK(note->text().contains(QStringLiteral("現在 1 個")));
    REQUIRE(tc.addTrack(model::TrackKind::Video, 2)); // a third video layer below
    CHECK(note->text().contains(QStringLiteral("レイヤー 2〜3")));
    layers->setValue(1);
    CHECK(clipOn(s, 0).camera.targetLayers == 1);
    CHECK(note->text().contains(QStringLiteral("レイヤー 2〜2")));
    s.undo();
    CHECK(clipOn(s, 0).camera.targetLayers == 0);

    // A second camera below the first is not used, and says so.
    REQUIRE(tc.addCameraClip(s.timeline().tracks[2].id, 0));
    const auto second = s.timeline().tracks[2].clips.front().id;
    tc.select({second});
    bool saysUnused = false;
    for (auto* l : panel.findChildren<QLabel*>()) {
        saysUnused = saysUnused || (l->isVisibleTo(&panel) && l->text().contains(QStringLiteral("使われていません")));
    }
    CHECK(saysUnused);
    CHECK(model::cameraAt(s.timeline(), 5).ignoredCameras == std::vector<model::ClipId>{second});
}

TEST_CASE("preview: camera operation mode and the 3D gizmo", "[camera][camera-ui][phase5]")
{
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // canvas 480x270
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286); // 1 widget px per canvas px
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());

    // Without a camera, camera mode does nothing (and changes nothing).
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    const auto text = clipOn(s, 1).id;
    REQUIRE(s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        return model::edit::setRenderMode(tl, text, model::RenderMode::Extended);
    }));
    interaction.setCameraMode(true);
    const auto steps = s.history().size();
    interaction.press(map.map(QPointF(240, 135)), Qt::NoModifier);
    interaction.move(map.map(QPointF(280, 135)), Qt::NoModifier);
    interaction.release();
    CHECK(s.history().size() == steps);
    interaction.setCameraMode(false);

    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 0));
    tc.select({text});
    tc.setPlayhead(2);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 2 && presenter.currentBoxes().size() == 1; }));

    // The gizmo of the selected 3D object: dragging the X arrow moves X.
    auto g = interaction.currentGizmo();
    REQUIRE(g);
    const GizmoHandle* x = nullptr;
    for (const auto& h : g->handles) {
        x = h.axis == GizmoAxis::X ? &h : x;
    }
    REQUIRE(x);
    const QPointF onArrow = (x->line[0] + x->line[1]) / 2.0;
    CHECK(interaction.hitTest(map.map(onArrow)) == PreviewInteraction::Hit::Gizmo);
    const auto beforeGizmo = s.history().size();
    REQUIRE(interaction.press(map.map(onArrow), Qt::NoModifier));
    interaction.move(map.map(onArrow + QPointF(10, 0)), Qt::NoModifier);
    interaction.move(map.map(onArrow + QPointF(20, 7)), Qt::NoModifier);
    interaction.release();
    CHECK(clipOn(s, 1).transform.x == Approx(80)); // 20 canvas px x 4, depth scale 1
    CHECK(clipOn(s, 1).transform.y == 0.0);
    CHECK(s.history().size() == beforeGizmo + 1);
    s.undo();
    CHECK(clipOn(s, 1).transform.x == 0.0);

    // Rotate mode: rings; hidden gizmo: nothing to hit.
    interaction.setGizmoMode(GizmoMode::Rotate);
    g = interaction.currentGizmo();
    REQUIRE(g);
    CHECK(g->mode == GizmoMode::Rotate);
    interaction.setGizmoVisible(false);
    CHECK_FALSE(interaction.currentGizmo());
    interaction.setGizmoVisible(true);
    interaction.setGizmoMode(GizmoMode::Move);

    // Camera mode: a drag turns the camera (one undo step); objects are not moved.
    interaction.setCameraMode(true);
    CHECK_FALSE(interaction.currentGizmo()); // no object handles in camera mode
    const model::Transform textBefore = clipOn(s, 1).transform;
    REQUIRE(interaction.press(map.map(QPointF(240, 135)), Qt::NoModifier));
    interaction.move(map.map(QPointF(260, 135)), Qt::NoModifier);
    interaction.move(map.map(QPointF(280, 135)), Qt::NoModifier);
    interaction.release();
    CHECK(clipOn(s, 0).camera.rotationY == Approx(10)); // 40 px x 0.25°
    CHECK(clipOn(s, 1).transform == textBefore);
    s.undo(); // the whole drag is one step
    CHECK(clipOn(s, 0).camera.rotationY == 0.0);
    s.redo();
    CHECK(clipOn(s, 0).camera.rotationY == Approx(10));
    // Shift + drag moves; the wheel zooms; Ctrl + wheel moves forward.
    interaction.press(map.map(QPointF(240, 135)), Qt::ShiftModifier);
    interaction.move(map.map(QPointF(250, 135)), Qt::ShiftModifier);
    interaction.release();
    CHECK(clipOn(s, 0).camera.x != 0.0);
    CHECK(interaction.wheel(1, Qt::NoModifier));
    CHECK(clipOn(s, 0).camera.zoom == Approx(1.1));
    CHECK(interaction.wheel(1, Qt::NoModifier));
    CHECK(clipOn(s, 0).camera.zoom == Approx(1.21));
    const double z = clipOn(s, 0).camera.z;
    interaction.wheel(1, Qt::ControlModifier);
    CHECK(clipOn(s, 0).camera.z > z);
    // Reset: the default camera again (one undo step).
    CHECK(interaction.resetCamera());
    CHECK(clipOn(s, 0).camera == model::CameraSettings{});
    s.undo();
    CHECK(clipOn(s, 0).camera.zoom != 1.0);

    // Esc leaves camera mode; the wheel then does nothing.
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(view->widget(), &esc);
    CHECK_FALSE(interaction.cameraMode());
    CHECK_FALSE(interaction.wheel(1, Qt::NoModifier));
}

TEST_CASE("camera keyframes from the properties and the preview", "[camera][camera-ui][phase6]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(380, 1400);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 0));
    REQUIRE(clipOn(s, 0).kind == model::ClipKind::Camera);
    auto spin = [&](const char* name) {
        auto* w = panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
        REQUIRE(w);
        return w;
    };
    // Key Z at frame 0, then change it at frame 60: a second keyframe.
    tc.setPlayhead(0);
    auto* keyZ = panel.findChild<KeyframeButton*>(QStringLiteral("key.camera.z"));
    REQUIRE(keyZ);
    keyZ->click();
    REQUIRE(model::animationOf(clipOn(s, 0), model::param::kCameraZ));
    tc.setPlayhead(60);
    spin("camera.z")->setValue(-400);
    const model::Animation* z = model::animationOf(clipOn(s, 0), model::param::kCameraZ);
    REQUIRE(z);
    CHECK(z->keys.size() == 2);
    CHECK(z->find(60)->value == -400.0);
    // In between, the panel shows the value at the playhead.
    tc.setPlayhead(30);
    CHECK(spin("camera.z")->value() == Approx(-712.0));
    // Not animated: the plain value, at any frame.
    spin("camera.x")->setValue(50);
    CHECK(clipOn(s, 0).camera.x == 50.0);
    CHECK_FALSE(model::animationOf(clipOn(s, 0), model::param::kCameraX));

    // The angle of view is animated through the focal length (both buttons drive one value).
    auto* keyFov = [&] {
        for (auto* k : panel.findChildren<KeyframeButton*>(QStringLiteral("key.camera.focalLength"))) {
            if (k->parentWidget() == spin("camera.fieldOfView")->parentWidget()) {
                return k;
            }
        }
        return static_cast<KeyframeButton*>(nullptr);
    }();
    REQUIRE(keyFov);
    keyFov->click();
    REQUIRE(model::animationOf(clipOn(s, 0), model::param::kCameraFocalLength));

    // The preview's camera operation keys an animated value at the playhead.
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4);
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286);
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    interaction.setCameraMode(true);
    tc.setPlayhead(90);
    REQUIRE(interaction.press(QPointF(248, 143), Qt::ControlModifier));
    interaction.release();
    CHECK(interaction.wheel(1, Qt::ControlModifier)); // dolly: Z is animated
    z = model::animationOf(clipOn(s, 0), model::param::kCameraZ);
    REQUIRE(z->find(90));
    CHECK(z->find(90)->value > -400.0);
    CHECK(z->keys.size() == 3);
    s.undo();
    CHECK(model::animationOf(clipOn(s, 0), model::param::kCameraZ)->keys.size() == 2);
}

TEST_CASE("bezier dialog: presets and control points", "[camera][camera-ui][phase6]")
{
    BezierDialog dialog(model::kDefaultBezier);
    CHECK(dialog.handles() == model::kDefaultBezier);
    auto* preset = dialog.findChild<QComboBox*>(QStringLiteral("bezier.preset"));
    REQUIRE(preset);
    preset->setCurrentIndex(2); // ease-in
    CHECK(dialog.handles() == model::BezierHandles{0.42, 0.0, 1.0, 1.0});
    auto* y1 = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("bezier.1"));
    REQUIRE(y1);
    y1->setValue(1.5);
    CHECK(dialog.handles()[1] == 1.5);
    auto* x1 = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("bezier.0"));
    x1->setValue(2.0); // time stays within 0..1
    CHECK(dialog.handles()[0] == 1.0);
    CHECK(model::validBezier(dialog.handles()));
}
