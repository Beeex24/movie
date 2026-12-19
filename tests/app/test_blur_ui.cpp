// Effect phase 3: dragging an effect point (radial blur centre) on the preview.

#include "../media/TestMedia.h"

#include "AppSession.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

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

bool near(const QPointF& a, const QPointF& b, double tol = 0.51)
{
    return std::abs(a.x() - b.x()) <= tol && std::abs(a.y() - b.y()) <= tol;
}

} // namespace

TEST_CASE("preview: drag the radial blur centre (rotation, scale, keyframes, undo, lock)", "[effects-ui][blur-effects]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // canvas 480x270, 1 canvas px = 4 project px
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286); // 1 widget px per canvas px
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();

    s.importer().importPaths({toQString(mediaPath("image.png"))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    REQUIRE(tc.placeAssets({s.library().assets().back().id}, s.timeline().tracks[0].id, 0));
    const auto clipId = s.timeline().tracks[0].clips[0].id;
    model::Transform half;
    half.scaleX = half.scaleY = 0.5; // effect values x 0.5 x 1/4 preview = x 0.125 canvas px
    const model::Effect blur = model::makeEffect(*model::findEffectInfo(model::effect_type::kRadialBlur));
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        auto r = model::edit::setTransform(tl, clipId, half);
        return r ? model::edit::addEffect(tl, clipId, blur, 0) : r;
    }));
    tc.select({clipId});
    tc.setPlayhead(10);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 10 && presenter.currentBoxes().size() == 1; }));
    const auto box = presenter.currentBoxes().front();

    // The point starts at the object's centre.
    auto points = interaction.effectPoints();
    REQUIRE(points.size() == 1);
    CHECK(points[0].key == "center");
    CHECK(near(points[0].canvas, QPointF(box.centerX, box.centerY)));

    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF at = map.map(points[0].canvas);
    CHECK(interaction.hitTest(at) == PreviewInteraction::Hit::EffectPoint); // before the object body
    const auto steps = s.history().size();
    REQUIRE(interaction.press(at, Qt::NoModifier));
    interaction.move(at + QPointF(10, 5), Qt::NoModifier);
    interaction.move(at + QPointF(20, 10), Qt::NoModifier);
    interaction.release();
    const auto& fx = [&]() -> const model::Effect& { return s.timeline().findClip(clipId)->effects[0]; };
    CHECK(fx().value("center.x") == 160.0); // 20 canvas px / 0.125
    CHECK(fx().value("center.y") == 80.0);
    CHECK(s.history().size() == steps + 1);  // the whole drag is one undo step
    CHECK(s.timeline().findClip(clipId)->transform.x == 0.0); // the object itself did not move

    // Rotated object: the point turns with it, and dragging follows the rotation.
    REQUIRE(s.editTimeline(QStringLiteral("r"), [&](model::Timeline& tl) {
        model::Transform t = half;
        t.rotation = 90;
        return model::edit::setTransform(tl, clipId, t);
    }));
    REQUIRE(waitUntil([&] { return presenter.currentBoxes().front().rotation == 90.0; }));
    points = interaction.effectPoints();
    REQUIRE(points.size() == 1);
    CHECK(near(points[0].canvas, QPointF(box.centerX - 10, box.centerY + 20))); // (20, 10) turned 90°
    const QPointF p2 = map.map(points[0].canvas);
    interaction.press(p2, Qt::NoModifier);
    interaction.move(p2 + QPointF(0, 10), Qt::NoModifier); // down on screen = +x of the object
    interaction.release();
    CHECK(fx().value("center.x") == 240.0);
    CHECK(fx().value("center.y") == 80.0);

    // Keyframed centre: dragging sets a keyframe at the playhead.
    const std::string path = model::param::effect(blur.id, "center.x");
    REQUIRE(s.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
        return model::edit::setKeyframe(tl, clipId, path, {0, 0.0, model::Interpolation::Linear});
    }));
    REQUIRE(waitUntil([&] { return std::abs(interaction.effectPoints().front().canvas.y() - box.centerY) < 0.6; }));
    const QPointF p3 = map.map(interaction.effectPoints().front().canvas);
    interaction.press(p3, Qt::NoModifier);
    interaction.move(p3 + QPointF(0, 5), Qt::NoModifier);
    interaction.release();
    const auto& anim = fx().animations.at("center.x");
    REQUIRE(anim.find(10));
    CHECK(anim.find(10)->value == 40.0);
    CHECK(anim.find(0)->value == 0.0);

    // Undo goes back step by step.
    s.undo();
    CHECK_FALSE(fx().animations.at("center.x").find(10));

    // Disabled effects show no point; locked tracks cannot be edited.
    REQUIRE(tc.setTrackLocked(s.timeline().tracks[0].id, true));
    REQUIRE(waitUntil([&] { return !interaction.effectPoints().empty(); }));
    const QPointF p4 = map.map(interaction.effectPoints().front().canvas);
    const auto before = fx();
    interaction.press(p4, Qt::NoModifier);
    interaction.move(p4 + QPointF(30, 30), Qt::NoModifier);
    interaction.release();
    CHECK(fx() == before);
    REQUIRE(tc.setTrackLocked(s.timeline().tracks[0].id, false));
    REQUIRE(s.editTimeline(QStringLiteral("off"), [&](model::Timeline& tl) {
        return model::edit::setEffectEnabled(tl, clipId, blur.id, false);
    }));
    CHECK(interaction.effectPoints().empty());
}


TEST_CASE("preview: rotation and scale pivots are placed from the object's position", "[effects-ui][transform-effects]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4);
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286);
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();
    s.importer().importPaths({toQString(mediaPath("image.png"))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    REQUIRE(tc.placeAssets({s.library().assets().back().id}, s.timeline().tracks[0].id, 0));
    const auto clipId = s.timeline().tracks[0].clips[0].id;
    // A crop first moves the image centre away from the object's position.
    model::Effect crop = model::makeEffect(*model::findEffectInfo(model::effect_type::kCrop));
    crop.params["left"] = 400; // project px -> the centre moves 50 canvas px right
    model::Effect rot = model::makeEffect(*model::findEffectInfo(model::effect_type::kRotate));
    model::Transform t;
    t.x = -200; // anchor 50 canvas px left of the canvas centre
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        auto r = model::edit::setTransform(tl, clipId, t);
        r = r ? model::edit::addEffect(tl, clipId, crop, 0) : r;
        return r ? model::edit::addEffect(tl, clipId, rot, 1) : r;
    }));
    tc.select({clipId});
    tc.setPlayhead(3);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 3 && presenter.currentBoxes().size() == 1; }));
    const auto box = presenter.currentBoxes().front();
    CHECK(std::abs(box.anchorX - (240.0 - 50.0)) < 1e-6);
    CHECK(std::abs(box.centerX - box.anchorX - 50.0) < 1e-6);
    const auto points = interaction.effectPoints();
    REQUIRE(points.size() == 1);
    CHECK(near(points[0].canvas, QPointF(box.anchorX, box.anchorY))); // at the object's position, not the image centre

    // Drag it 12 canvas px right = 48 object px; then a half turn swings the image around it.
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF at = map.map(points[0].canvas);
    interaction.press(at, Qt::NoModifier);
    interaction.move(at + QPointF(12, 0), Qt::NoModifier);
    interaction.release();
    const auto& fx = [&]() -> const model::Effect& { return s.timeline().findClip(clipId)->effects[1]; };
    CHECK(fx().value("center.x") == 48.0);
    REQUIRE(s.editTimeline(QStringLiteral("a"), [&](model::Timeline& tl) {
        return model::edit::setEffectParam(tl, clipId, rot.id, "angle", 180);
    }));
    // Image centre was 50 px right of the anchor; around a pivot 12 px right it ends 26 px left.
    REQUIRE(waitUntil([&] { return std::abs(presenter.currentBoxes().front().centerX - (box.anchorX - 26.0)) < 0.6; }));
}
