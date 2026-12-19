// Camera phase 1: extended (3D) drawing in the UI — properties, preview,
// rendering, undo and saving.

#include "../media/TestMedia.h"

#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "actions/EditBindings.h"
#include "timeline/TimelinePanel.h"
#include "keyframes/BezierDialog.h"
#include "panels/PreviewPanel.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/FrameRenderer.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QLabel>
#include <QTemporaryDir>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <functional>
#include <tuple>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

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

model::AssetId importReady(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    return s.library().assets().back().id;
}

const model::Clip& firstClip(AppSession& s)
{
    return s.timeline().tracks[0].clips.front();
}

bool setMode(AppSession& s, model::RenderMode mode)
{
    const auto id = firstClip(s).id;
    return s.editTimeline(QStringLiteral("mode"),
                          [&](model::Timeline& tl) { return model::edit::setRenderMode(tl, id, mode); })
        .ok;
}

bool setPlacement(AppSession& s, const model::Transform& t)
{
    const auto id = firstClip(s).id;
    return s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) { return model::edit::setTransform(tl, id, t); })
        .ok;
}

} // namespace

TEST_CASE("properties: switching to extended drawing and editing 3D values", "[camera][extended-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(360, 1200);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0));
    REQUIRE(panel.shownClip() == firstClip(s).id);

    auto* mode = panel.findChild<QComboBox*>(QStringLiteral("prop.renderMode"));
    REQUIRE(mode);
    auto spin = [&](const char* name) {
        auto* w = panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
        REQUIRE(w);
        return w;
    };
    // Standard: the 3D values are hidden.
    CHECK(mode->currentIndex() == 0);
    for (const char* name : {"prop.z", "prop.rotationX", "prop.rotationY", "prop.scaleZ", "prop.anchorX"}) {
        CHECK_FALSE(spin(name)->isVisibleTo(&panel));
    }
    spin("prop.x")->setValue(40);
    spin("prop.rotation")->setValue(15);

    // Switch: one undo step, the placement stays, the 3D rows appear.
    const auto steps = s.history().size();
    mode->setCurrentIndex(1);
    CHECK(firstClip(s).renderMode == model::RenderMode::Extended);
    CHECK(s.history().size() == steps + 1);
    CHECK(firstClip(s).transform.x == 40.0);
    CHECK(firstClip(s).transform.rotation == 15.0);
    for (const char* name : {"prop.z", "prop.rotationX", "prop.rotationY", "prop.scaleZ", "prop.anchorX",
                             "prop.anchorY", "prop.anchorZ"}) {
        CHECK(spin(name)->isVisibleTo(&panel));
    }
    bool zLabel = false;
    for (auto* l : panel.findChildren<QLabel*>()) {
        zLabel = zLabel || (l->text() == QStringLiteral("Z回転") && l->isVisibleTo(&panel));
    }
    CHECK(zLabel);

    spin("prop.z")->setValue(512);
    spin("prop.rotationX")->setValue(30);
    spin("prop.rotationY")->setValue(-45);
    spin("prop.scaleZ")->setValue(200);
    spin("prop.anchorX")->setValue(12);
    spin("prop.anchorY")->setValue(-8);
    spin("prop.anchorZ")->setValue(4);
    const model::Transform& t = firstClip(s).transform;
    CHECK(t.z == 512.0);
    CHECK(t.rotationX == 30.0);
    CHECK(t.rotationY == -45.0);
    CHECK(t.scaleZ == 2.0);
    CHECK(t.anchorX == 12.0);
    CHECK(t.anchorY == -8.0);
    CHECK(t.anchorZ == 4.0);

    // Undo the anchor Z, then everything back to standard drawing.
    s.undo();
    CHECK(firstClip(s).transform.anchorZ == 0.0);
    CHECK(spin("prop.anchorZ")->value() == 0.0);
    while (firstClip(s).renderMode == model::RenderMode::Extended && s.history().canUndo()) {
        s.undo();
    }
    CHECK(firstClip(s).renderMode == model::RenderMode::Standard);
    CHECK(mode->currentIndex() == 0);
    CHECK_FALSE(spin("prop.z")->isVisibleTo(&panel));
    s.redo();
    CHECK(firstClip(s).renderMode == model::RenderMode::Extended);
    CHECK(mode->currentIndex() == 1);

    // Keyframe on Z through its key button.
    auto* key = panel.findChild<QWidget*>(QStringLiteral("key.transform.z"));
    REQUIRE(key);
    CHECK(key->isVisibleTo(&panel));
}

TEST_CASE("preview: extended objects are drawn in perspective and moved by depth", "[camera][extended-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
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

    const auto image = importReady(s, "image.png"); // fills the frame: 480x270 on the canvas
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[0].id, 0));
    tc.setPlayhead(5);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 5 && presenter.currentBoxes().size() == 1; }));
    CHECK_FALSE(presenter.currentBoxes().front().projected);

    REQUIRE(setMode(s, model::RenderMode::Extended));
    model::Transform t = firstClip(s).transform;
    t.z = 1024; // twice as far: half size
    REQUIRE(setPlacement(s, t));
    REQUIRE(waitUntil([&] {
        return !presenter.currentBoxes().empty() && presenter.currentBoxes().front().projected &&
               std::abs(presenter.currentBoxes().front().quad[2] - presenter.currentBoxes().front().quad[0] - 240) < 1;
    }));
    const LayerBox box = presenter.currentBoxes().front();
    CHECK(box.depthScale == 0.5);
    CHECK(std::abs(box.quad[5] - box.quad[1] - 135) < 1);
    // The outline is the projected quad; no 2D corner / rotation handles.
    const QPolygonF outline = PreviewInteraction::outline(box);
    REQUIRE(outline.size() == 4);
    CHECK(outline[0] == QPointF(box.quad[0], box.quad[1]));
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    tc.select({firstClip(s).id});
    CHECK(interaction.hitTest(map.map(QPointF(box.quad[4], box.quad[5]))) != PreviewInteraction::Hit::Corner);

    // Dragging the body (the gizmo, on by default, sits at the centre: hidden here;
    // the gizmo's own drags are tested in test_camera_ui).
    interaction.setGizmoVisible(false);
    // Drag 30 canvas px: at depth scale 0.5 and a 1/4 preview that is 240 project px.
    const auto steps = s.history().size();
    const QPointF c = map.map(QPointF(240, 135));
    REQUIRE(interaction.press(c, Qt::NoModifier));
    interaction.move(c + QPointF(30, -15), Qt::NoModifier);
    interaction.release();
    CHECK(firstClip(s).transform.x == 240.0);
    CHECK(firstClip(s).transform.y == -120.0);
    CHECK(firstClip(s).transform.z == 1024.0);
    CHECK(s.history().size() == steps + 1);
}

TEST_CASE("rendering: extended drawing changes only extended objects; save and reload", "[camera][extended-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    auto& tc = s.timelineController();
    const auto image = importReady(s, "image.png");
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[0].id, 0));
    model::Transform t;
    t.scaleX = t.scaleY = 0.5;
    t.rotationY = 50; // ignored while standard
    t.z = 300;
    REQUIRE(setPlacement(s, t));

    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    FrameRenderer renderer;
    auto renderNow = [&] { return renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), paths); };
    const RgbaImage standard = renderNow();

    // Standard drawing ignores the 3D values: same picture as without them.
    model::Transform flat = t;
    flat.rotationY = 0;
    flat.z = 0;
    REQUIRE(setPlacement(s, flat));
    const bool unchanged = renderNow().pixels == standard.pixels;
    CHECK(unchanged);
    REQUIRE(setPlacement(s, t));

    REQUIRE(setMode(s, model::RenderMode::Extended));
    const RgbaImage extended = renderNow();
    const bool changed = extended.pixels != standard.pixels;
    CHECK(changed);
    // Further away and turned: fewer non-black pixels than the flat picture.
    auto lit = [](const RgbaImage& img) {
        int n = 0;
        for (std::size_t i = 0; i < img.pixels.size(); i += 4) {
            n += (img.pixels[i] | img.pixels[i + 1] | img.pixels[i + 2]) > 16 ? 1 : 0;
        }
        return n;
    };
    CHECK(lit(extended) < lit(standard) * 3 / 4);
    CHECK(lit(extended) > 0);

    // Save and open again: the same picture.
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("camera.destiny"));
    REQUIRE(s.saveProject(file).isEmpty());
    AppSession reopened;
    REQUIRE(reopened.openProject(file).isEmpty());
    const model::Clip& c = reopened.timeline().tracks[0].clips.front();
    CHECK(c.renderMode == model::RenderMode::Extended);
    CHECK(c.transform == t);
    // Opened media is checked again in the background before it is drawn.
    REQUIRE(waitUntil([&] {
        for (const auto& a : reopened.library().assets()) {
            if (a.status != model::AssetStatus::Ready) {
                return false;
            }
        }
        return true;
    }));
    AssetPaths paths2;
    for (const auto& a : reopened.library().assets()) {
        paths2[a.id] = a.path;
    }
    FrameRenderer renderer2;
    const bool same =
        renderer2.render(render::buildFramePlan(reopened.project(), 0, 480, 270), paths2).pixels == extended.pixels;
    CHECK(same);
}

TEST_CASE("rendering: extended objects on different layers are drawn by depth", "[camera][extended-ui][phase2]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    auto& tc = s.timelineController();
    const auto image = importReady(s, "image.png");
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[0].id, 0));
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[1].id, 0)); // drawn on top (lower track)
    auto set = [&](std::size_t track, model::RenderMode mode, double z, double x) {
        const auto id = s.timeline().tracks[track].clips.front().id;
        REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
            model::Transform t;
            t.scaleX = t.scaleY = 0.5;
            t.z = z;
            t.x = x;
            auto r = model::edit::setRenderMode(tl, id, mode);
            return r ? model::edit::setTransform(tl, id, t) : r;
        }));
    };
    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    FrameRenderer renderer;
    auto renderNow = [&](LayerBoxes* boxes = nullptr) {
        return renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), paths, boxes);
    };
    auto centre = [](const RgbaImage& img) {
        const std::uint8_t* p = img.pixel(img.width / 2, img.height / 2);
        return std::array<int, 3>{p[0], p[1], p[2]};
    };

    // Track 1 near (z -300, larger), track 2 far (z 600) but on top in layer order,
    // shifted so the two pictures differ in the centre.
    set(0, model::RenderMode::Extended, -300, 0);
    set(1, model::RenderMode::Extended, 600, 200);
    LayerBoxes boxes;
    const RgbaImage both = renderNow(&boxes);
    // Boxes: drawn back to front, so the nearest object is the last (picked first).
    REQUIRE(boxes.size() == 2);
    CHECK(boxes.back().clip == s.timeline().tracks[0].clips.front().id);

    // Only the near object visible: the centre is the same as with both.
    set(1, model::RenderMode::Extended, 600, 5000);
    CHECK(centre(renderNow()) == centre(both));

    // Standard drawing for the far object: layer order again, it covers the near one.
    set(1, model::RenderMode::Standard, 600, 0);
    const RgbaImage standardTop = renderNow();
    set(0, model::RenderMode::Standard, 0, 5000);
    CHECK(centre(standardTop) == centre(renderNow()));
}

// Not run by default: writes pictures for a visual check
// (destiny_ui_tests "[visual]" with DESTINY_VISUAL_DIR set).
TEST_CASE("visual check of extended drawing", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty() || !QFileInfo::exists(mediaPath("image.png").string().c_str())) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    AppSession s;
    auto& tc = s.timelineController();
    const auto image = importReady(s, "image.png");
    const auto v1 = s.timeline().tracks[0].id;
    REQUIRE(tc.placeAssets({image}, v1, 0));
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    auto place = [&](std::size_t track, model::RenderMode mode, const model::Transform& t) {
        const auto id = s.timeline().tracks[track].clips.front().id;
        REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
            auto r = model::edit::setRenderMode(tl, id, mode);
            return r ? model::edit::setTransform(tl, id, t) : r;
        }));
    };
    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    FrameRenderer renderer;
    auto save = [&](const char* name) {
        const RgbaImage img = renderer.render(render::buildFramePlan(s.project(), 0, 960, 540), paths);
        QImage q(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        REQUIRE(q.save(out + QStringLiteral("/") + QString::fromLatin1(name)));
    };
    model::Transform pic;
    pic.scaleX = pic.scaleY = 0.6;
    model::Transform text;
    text.y = 300;
    place(0, model::RenderMode::Standard, pic);
    place(1, model::RenderMode::Standard, text);
    save("1_standard.png");
    pic.rotationY = 55;
    pic.z = 400;
    pic.x = -250;
    text.rotationX = 60;
    text.z = 200;
    text.scaleX = text.scaleY = 2;
    place(0, model::RenderMode::Extended, pic);
    place(1, model::RenderMode::Extended, text);
    save("2_extended.png");
    pic = model::Transform{};
    pic.rotationX = 80;
    pic.y = 250;
    pic.scaleX = pic.scaleY = 3;
    place(0, model::RenderMode::Extended, pic);
    save("3_floor.png");

    // Phase 2: two pictures crossing in an X (seen slightly from above), and the text in front.
    const auto textId = s.timeline().tracks[1].clips.front().id;
    REQUIRE(s.editTimeline(QStringLiteral("rm"), [&](model::Timeline& tl) {
        return model::edit::deleteClips(tl, {textId});
    }));
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[1].id, 0));
    model::Transform left;
    left.scaleX = left.scaleY = 0.7;
    left.rotationY = 35;
    left.rotationX = -15;
    model::Transform right = left;
    right.rotationY = -35;
    place(0, model::RenderMode::Extended, left);
    place(1, model::RenderMode::Extended, right);
    save("5_depth_cross.png");

    // Phase 3: the same scene filmed by a camera control object from the upper right, looking at the centre.
    REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 0));
    model::CameraSettings cam;
    cam.x = 1100;
    cam.y = -600;
    cam.z = -1300;
    cam.useTarget = true;
    cam.zoom = 1.2;
    const auto camId = s.timeline().tracks[0].clips.front().id;
    REQUIRE(s.editTimeline(QStringLiteral("cam"), [&](model::Timeline& tl) {
        return model::edit::setCamera(tl, camId, cam);
    }));
    save("6_camera.png");

    // The properties of an extended object.
    PropertiesPanel panel(s);
    panel.resize(380, 980);
    panel.show();
    tc.select({s.timeline().tracks[2].clips.front().id});
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/4_properties.png")));
    tc.select({camId});
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/7_camera_properties.png")));

    // Phase 4: the camera films only the layer right below it; the timeline shows the range.
    model::CameraSettings one = cam;
    one.targetLayers = 1;
    REQUIRE(s.editTimeline(QStringLiteral("cam1"), [&](model::Timeline& tl) {
        return model::edit::setCamera(tl, camId, one);
    }));
    save("8_camera_one_layer.png");
    ActionManager actions;
    registerAppActions(actions);
    bindEditActions(actions, s);
    TimelinePanel timeline(actions, s);
    timeline.resize(1100, 330);
    timeline.show();
    tc.select({camId});
    QApplication::processEvents();
    REQUIRE(timeline.grab().save(out + QStringLiteral("/9_timeline.png")));

    // Phase 5: the preview with the 3D gizmo and in camera operation mode.
    PreviewPanel preview(actions, s);
    preview.resize(980, 640);
    preview.show();
    tc.select({s.timeline().tracks[1].clips.front().id});
    tc.setPlayhead(3);
    REQUIRE(waitUntil([&] {
        return preview.presenter().currentFrame() == 3 && !preview.presenter().currentBoxes().empty();
    }));
    QApplication::processEvents();
    REQUIRE(preview.grab().save(out + QStringLiteral("/10_gizmo_move.png")));
    preview.interaction().setGizmoMode(GizmoMode::Rotate);
    QApplication::processEvents();
    REQUIRE(preview.grab().save(out + QStringLiteral("/11_gizmo_rotate.png")));
    preview.interaction().setCameraMode(true);
    QApplication::processEvents();
    REQUIRE(preview.grab().save(out + QStringLiteral("/12_camera_mode.png")));
    preview.interaction().setCameraMode(false);

    // Phase 6: the camera orbits from the right to the left (keyframes on X and Z, Smooth),
    // three frames side by side.
    REQUIRE(s.editTimeline(QStringLiteral("anim"), [&](model::Timeline& tl) {
        model::CameraSettings plain = one;
        plain.targetLayers = 0;
        if (auto r = model::edit::setCamera(tl, camId, plain); !r) {
            return r;
        }
        using namespace model::param;
        for (auto [frame, x, z] : {std::tuple{0, 1300.0, -900.0}, std::tuple{60, 0.0, -1500.0},
                                   std::tuple{120, -1300.0, -900.0}}) {
            for (auto [path, v] : {std::pair{kCameraX, x}, std::pair{kCameraZ, z}}) {
                if (auto r = model::edit::setKeyframe(tl, camId, path, {frame, v, model::Interpolation::Smooth}); !r) {
                    return r;
                }
            }
        }
        return model::EditResult::success();
    }));
    QImage strip(3 * 480, 270, QImage::Format_RGBA8888);
    {
        QPainter painter(&strip);
        int i = 0;
        for (std::int64_t frame : {0, 60, 120}) {
            const RgbaImage img = renderer.render(render::buildFramePlan(s.project(), frame, 480, 270), paths);
            painter.drawImage(i++ * 480, 0,
                              QImage(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888));
        }
    }
    REQUIRE(strip.save(out + QStringLiteral("/13_camera_animation.png")));
    tc.select({camId});
    tc.setPlayhead(30);
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/14_camera_keyframes.png")));
    BezierDialog bezier(model::BezierHandles{0.34, 1.56, 0.64, 1.0});
    bezier.resize(320, 420);
    bezier.show();
    QApplication::processEvents();
    REQUIRE(bezier.grab().save(out + QStringLiteral("/15_bezier.png")));
}
