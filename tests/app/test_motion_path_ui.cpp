// 移動経路: the path of the selected object on the preview, dragging its keyframes.

#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "actions/EditBindings.h"
#include "keyframes/KeyframeButton.h"
#include "keyframes/MotionButton.h"
#include "panels/PreviewPanel.h"
#include "properties/PropertiesPanel.h"
#include "preview/FrameRenderer.h"
#include "preview/MotionPath.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"

#include <QApplication>
#include <QMenu>
#include <QElapsedTimer>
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

double dist(const QPointF& a, const QPointF& b)
{
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

struct Preview {
    AppSession s;
    PreviewPresenter presenter{s};
    QWidget host;
    PreviewView* view = nullptr;
    std::unique_ptr<PreviewInteraction> interaction;
    QTransform map;

    Preview()
    {
        presenter.setScaleDivisor(4); // canvas 480x270
        view = createPreviewView(&host);
        view->setCanvasSize(presenter.canvasSize());
        view->widget()->resize(496, 286);
        host.resize(496, 286);
        host.show();
        interaction = std::make_unique<PreviewInteraction>(s, presenter, *view);
        map = canvasToWidget(view->widget()->size(), view->canvasSize());
    }
    bool key(const model::ClipId& id, const char* path, std::int64_t frame, double v)
    {
        return s.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
                    return model::edit::setKeyframe(tl, id, path, {frame, v});
                }).ok;
    }
    void showFrame(std::int64_t frame)
    {
        s.timelineController().setPlayhead(frame);
        REQUIRE(waitUntil([&] { return presenter.currentFrame() == frame && presenter.currentBoxes().size() == 1; }));
        QApplication::processEvents();
    }
};

} // namespace

TEST_CASE("motion path: 2D object, drawn through its keyframes, keyframes dragged", "[motion][motion-path]")
{
    Preview pv;
    auto& tc = pv.s.timelineController();
    REQUIRE(tc.addTextClip(pv.s.timeline().tracks[0].id, 0));
    const model::Clip& clip = pv.s.timeline().tracks[0].clips.front();
    const model::ClipId id = clip.id;
    const std::int64_t last = clip.duration - 1;
    tc.select({id});
    pv.showFrame(0);
    CHECK_FALSE(pv.interaction->currentMotionPath()); // does not move: no path

    REQUIRE(pv.key(id, model::param::kX, 0, -400.0));
    REQUIRE(pv.key(id, model::param::kX, last, 400.0));
    pv.showFrame(0);
    const auto path = pv.interaction->currentMotionPath();
    REQUIRE(path);
    REQUIRE(path->keys.size() == 2);
    const LayerBox box = pv.presenter.currentBoxes().front();
    CHECK(path->keys[0].canvas.x() == Approx(box.anchorX));
    CHECK(path->keys[1].canvas.x() == Approx(box.anchorX + 800.0 * pv.presenter.canvasScale()));
    CHECK(path->dots.size() == static_cast<std::size_t>(clip.duration));
    REQUIRE(path->lines.size() == 1);

    // Dragging the end point: only X moves (Y does not move, so it stays).
    const QPointF end = path->keys[1].canvas;
    CHECK(pv.interaction->hitTest(pv.map.map(end)) == PreviewInteraction::Hit::PathKey);
    const auto steps = pv.s.history().size();
    REQUIRE(pv.interaction->press(pv.map.map(end), Qt::NoModifier));
    pv.interaction->move(pv.map.map(end + QPointF(5, 0)), Qt::NoModifier);
    pv.interaction->move(pv.map.map(end + QPointF(10, 20)), Qt::NoModifier);
    pv.interaction->release();
    CHECK(pv.s.history().size() == steps + 1); // one undo step
    const model::Clip& after = *pv.s.timeline().findClip(id);
    CHECK(model::animationOf(after, model::param::kX)->keys.back().value ==
          Approx(400.0 + 10.0 / pv.presenter.canvasScale()));
    CHECK(model::animationOf(after, model::param::kX)->keys.front().value == -400.0);
    CHECK_FALSE(model::animationOf(after, model::param::kY));
    CHECK(after.transform.y == 0.0);
}

TEST_CASE("motion path: 3D object seen by a turned camera", "[motion][motion-path]")
{
    Preview pv;
    auto& tc = pv.s.timelineController();
    REQUIRE(tc.addCameraClip(pv.s.timeline().tracks[0].id, 0));
    REQUIRE(tc.addTextClip(pv.s.timeline().tracks[1].id, 0));
    const model::ClipId cam = pv.s.timeline().tracks[0].clips.front().id;
    const model::Clip& clip = pv.s.timeline().tracks[1].clips.front();
    const model::ClipId id = clip.id;
    const std::int64_t last = clip.duration - 1;
    REQUIRE(pv.s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        return model::edit::setRenderMode(tl, id, model::RenderMode::Extended);
    }));
    model::CameraSettings c = pv.s.timeline().findClip(cam)->camera;
    c.rotationY = 30.0;
    REQUIRE(pv.s.editTimeline(QStringLiteral("cam"),
                              [&](model::Timeline& tl) { return model::edit::setCamera(tl, cam, c); }));
    // An L-shaped move in X then Z, at constant speed (補間移動).
    for (const auto& [path, a, b, e] : {std::tuple{model::param::kX, 0.0, 300.0, 300.0},
                                        std::tuple{model::param::kY, 0.0, 0.0, -100.0},
                                        std::tuple{model::param::kZ, 0.0, 0.0, 600.0}}) {
        REQUIRE(pv.key(id, path, 0, a));
        REQUIRE(pv.key(id, path, last / 2, b));
        REQUIRE(pv.key(id, path, last, e));
    }
    model::Motion m;
    m.mode = model::MotionMode::Interpolated;
    REQUIRE(pv.s.editTimeline(QStringLiteral("m"), [&](model::Timeline& tl) {
        return model::edit::setMotion(tl, id, model::param::kX, m);
    }));
    tc.select({id});
    pv.showFrame(10);
    const auto path = pv.interaction->currentMotionPath();
    REQUIRE(path);
    REQUIRE(path->keys.size() == 3);
    // The point of the object at the playhead lies on the path where the object is drawn.
    const LayerBox box = pv.presenter.currentBoxes().front();
    REQUIRE(box.projected);
    const auto here = motionPathPoint(box, model::transformAt(*pv.s.timeline().findClip(id), 10),
                                      {model::transformAt(*pv.s.timeline().findClip(id), 10).x,
                                       model::transformAt(*pv.s.timeline().findClip(id), 10).y,
                                       model::transformAt(*pv.s.timeline().findClip(id), 10).z},
                                      pv.presenter.canvasScale());
    REQUIRE(here);
    CHECK(dist(*here, path->dots[10]) < 1e-6);

    // Dragging the middle keyframe moves it along the screen: it ends up under the mouse.
    const QPointF middle = path->keys[1].canvas;
    REQUIRE(pv.interaction->hitTest(pv.map.map(middle)) == PreviewInteraction::Hit::PathKey);
    REQUIRE(pv.interaction->press(pv.map.map(middle), Qt::NoModifier));
    pv.interaction->move(pv.map.map(middle + QPointF(-12, 9)), Qt::NoModifier);
    pv.interaction->release();
    pv.showFrame(11);
    pv.showFrame(10);
    const auto moved = pv.interaction->currentMotionPath();
    REQUIRE(moved);
    CHECK(dist(moved->keys[1].canvas, middle + QPointF(-12, 9)) < 1.5); // rounding to whole pixels
    CHECK(dist(moved->keys[0].canvas, path->keys[0].canvas) < 1e-6);
    // Still one path in 3D.
    CHECK(model::animationOf(*pv.s.timeline().findClip(id), model::param::kZ)->motion.mode ==
          model::MotionMode::Interpolated);
}

TEST_CASE("visual check of motion modes and paths", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    AppSession s;
    auto& tc = s.timelineController();
    REQUIRE(tc.addCameraClip(s.timeline().tracks[0].id, 0));
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    const model::ClipId cam = s.timeline().tracks[0].clips.front().id;
    const model::ClipId id = s.timeline().tracks[1].clips.front().id;
    const std::int64_t last = s.timeline().findClip(id)->duration - 1;
    REQUIRE(s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        return model::edit::setRenderMode(tl, id, model::RenderMode::Extended);
    }));
    model::CameraSettings c = s.timeline().findClip(cam)->camera;
    c.x = 900;
    c.y = -700;
    c.z = -1400;
    c.useTarget = true;
    REQUIRE(s.editTimeline(QStringLiteral("cam"), [&](model::Timeline& tl) { return model::edit::setCamera(tl, cam, c); }));
    // A path around the scene: X / Y / Z keyframes, 補間移動 with 加速・減速.
    const std::array<std::array<double, 4>, 5> keys{{
        {0, -600, 0, 400}, {0.25, 0, -250, 800}, {0.5, 600, 0, 400}, {0.75, 0, 200, -100}, {1.0, -600, 0, 400}}};
    for (const auto& k : keys) {
        const auto f = static_cast<std::int64_t>(std::lround(k[0] * static_cast<double>(last)));
        for (int axis = 0; axis < 3; ++axis) {
            const char* path = axis == 0 ? model::param::kX : axis == 1 ? model::param::kY : model::param::kZ;
            REQUIRE(s.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
                return model::edit::setKeyframe(tl, id, path, {f, k[static_cast<std::size_t>(axis) + 1]});
            }));
        }
    }
    model::Motion m;
    m.mode = model::MotionMode::Interpolated;
    m.accelerate = m.decelerate = true;
    REQUIRE(s.editTimeline(QStringLiteral("m"), [&](model::Timeline& tl) {
        return model::edit::setMotion(tl, id, model::param::kX, m);
    }));

    ActionManager actions;
    registerAppActions(actions);
    bindEditActions(actions, s);
    PreviewPanel preview(actions, s);
    preview.resize(980, 640);
    preview.show();
    tc.select({id});
    tc.setPlayhead(last / 8);
    REQUIRE(waitUntil([&] {
        return preview.presenter().currentFrame() == last / 8 && !preview.presenter().currentBoxes().empty();
    }));
    QApplication::processEvents();
    REQUIRE(preview.grab().save(out + QStringLiteral("/motion_path_3d.png")));

    // The same keyframes with 曲線移動: the timing of each keyframe is kept.
    m.mode = model::MotionMode::Curve;
    m.accelerate = m.decelerate = false;
    REQUIRE(s.editTimeline(QStringLiteral("m"), [&](model::Timeline& tl) {
        return model::edit::setMotion(tl, id, model::param::kX, m);
    }));
    tc.setPlayhead(last / 8 + 1);
    REQUIRE(waitUntil([&] { return preview.presenter().currentFrame() == last / 8 + 1; }));
    QApplication::processEvents();
    REQUIRE(preview.grab().save(out + QStringLiteral("/motion_path_curve.png")));

    // Properties with the 移動方法 buttons, and the list.
    PropertiesPanel panel(s);
    panel.resize(420, 980);
    panel.show();
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/motion_properties.png")));
    auto* button = panel.findChild<MotionButton*>(QStringLiteral("key.transform.x.motion"));
    REQUIRE(button);
    QMenu menu;
    button->populateMenu(menu);
    menu.popup(QPoint(0, 0));
    QApplication::processEvents();
    REQUIRE(menu.grab().save(out + QStringLiteral("/motion_menu.png")));
    menu.close();
    model::Motion r;
    r.mode = model::MotionMode::Random;
    r.interval = 4;
    r.smooth = true;
    MotionDialog dialog(r, 30.0);
    dialog.show();
    QApplication::processEvents();
    REQUIRE(dialog.grab().save(out + QStringLiteral("/motion_dialog.png")));
}
