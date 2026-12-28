#include "AppSession.h"
#include "effects/EffectsPanel.h"
#include "keyframes/KeyframeButton.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
using namespace destiny::model;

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

template <typename T>
T* child(QWidget& w, const QString& name)
{
    QApplication::processEvents();
    auto* found = w.findChild<T*>(name);
    INFO(name.toStdString());
    REQUIRE(found);
    return found;
}

void trigger(KeyframeButton* key, const char* actionName)
{
    QMenu menu;
    key->populateMenu(menu);
    const auto actions = menu.findChildren<QAction*>(QString::fromLatin1(actionName));
    REQUIRE(actions.size() == 1);
    REQUIRE(actions.front()->isEnabled());
    actions.front()->trigger();
}

const Clip& firstClip(AppSession& s)
{
    return s.timeline().tracks[0].clips.at(0);
}

} // namespace

TEST_CASE("properties panel: keyframe button, values at the playhead, curves", "[keyframes-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(380, 1000);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 10)); // frames 10.. (selected)
    const ClipId id = firstClip(s).id;

    auto* xKey = child<KeyframeButton>(panel, QStringLiteral("key.transform.x"));
    auto* xSpin = child<QDoubleSpinBox>(panel, QStringLiteral("prop.x"));
    CHECK(xKey->state() == KeyframeButton::State::Off);

    // Start animating at clip frame 0 with the current value.
    tc.setPlayhead(10);
    xSpin->setValue(-100);
    xKey->click();
    REQUIRE(animationOf(firstClip(s), param::kX));
    CHECK(xKey->state() == KeyframeButton::State::OnKey);
    CHECK(animationOf(firstClip(s), param::kX)->find(0)->value == -100.0);
    // The button stands for the whole position: Y is keyed at the same frame.
    REQUIRE(animationOf(firstClip(s), param::kY));
    CHECK(animationOf(firstClip(s), param::kY)->find(0));
    CHECK_FALSE(panel.findChild<KeyframeButton*>(QStringLiteral("key.transform.y")));

    // Elsewhere: the button shows "animated", editing the value adds a key there.
    tc.setPlayhead(40); // clip frame 30
    CHECK(xKey->state() == KeyframeButton::State::Animated);
    xSpin->setValue(200);
    REQUIRE(animationOf(firstClip(s), param::kX)->find(30));
    CHECK(xKey->state() == KeyframeButton::State::OnKey);
    CHECK(firstClip(s).transform.x == -100.0); // the plain value is not touched

    // Between keys the panel shows the evaluated value.
    tc.setPlayhead(25);
    CHECK(xSpin->value() == 50.0);

    // Curve of the first key (right-click menu) changes the motion.
    tc.setPlayhead(10);
    trigger(xKey, "interp.easeIn");
    CHECK(animationOf(firstClip(s), param::kX)->find(0)->interp == Interpolation::EaseIn);
    tc.setPlayhead(25);
    CHECK(xSpin->value() < 50.0);

    // Navigation.
    trigger(xKey, "key.next");
    CHECK(tc.playhead() == 40);
    trigger(xKey, "key.prev");
    CHECK(tc.playhead() == 10);

    // Rotation keys are independent of X.
    auto* rotKey = child<KeyframeButton>(panel, QStringLiteral("key.transform.rotation"));
    CHECK(rotKey->state() == KeyframeButton::State::Off);

    // Removing the key at the playhead, then undo brings it back.
    xKey->click();
    CHECK_FALSE(animationOf(firstClip(s), param::kX)->find(0));
    s.undo();
    CHECK(animationOf(firstClip(s), param::kX)->find(0));

    // Clearing keeps the value seen at the playhead.
    tc.setPlayhead(40);
    trigger(xKey, "key.clear");
    CHECK_FALSE(animationOf(firstClip(s), param::kX));
    CHECK(firstClip(s).transform.x == 200.0);
    CHECK(xKey->state() == KeyframeButton::State::Off);

    // The preview follows keyframes.
    xKey->click(); // key at clip frame 30 with x = 200
    tc.setPlayhead(10);
    xSpin->setValue(-200);
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4);
    tc.setPlayhead(10);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 10 && presenter.currentBoxes().size() == 1; }));
    const double left = presenter.currentBoxes().front().centerX;
    tc.setPlayhead(40);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 40 && presenter.currentBoxes().size() == 1; }));
    CHECK(std::abs(presenter.currentBoxes().front().centerX - left - 400.0 / 4.0) < 1e-6);
    (void)id;
}

TEST_CASE("effects panel: effect parameters get keyframes", "[keyframes-ui]")
{
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(380, 900);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0));
    auto* add = child<QToolButton>(panel, QStringLiteral("fx.add"));
    QAction* blurAction = nullptr;
    for (QAction* a : add->menu()->actions()) {
        if (a->objectName() == QStringLiteral("fx.add.destiny.blur")) {
            blurAction = a;
        }
    }
    REQUIRE(blurAction);
    blurAction->trigger(); // rebuilds the menu: do not keep iterating it
    REQUIRE(firstClip(s).effects.size() == 1);
    const std::string path = param::effect(firstClip(s).effects[0].id, "radius");

    tc.setPlayhead(0);
    child<KeyframeButton>(panel, QStringLiteral("fx.0.radius.key"))->click();
    tc.setPlayhead(20);
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.radius"))->setValue(50);
    const Animation* a = animationOf(firstClip(s), path);
    REQUIRE(a);
    CHECK(a->keys.size() == 2);
    CHECK(firstClip(s).effects[0].value("radius") == 10.0); // plain value untouched

    tc.setPlayhead(10);
    CHECK(child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.radius"))->value() == 30.0);
    CHECK(keyframeFrames(firstClip(s)) == std::vector<std::int64_t>{0, 20});
}

TEST_CASE("point-to-point move: create it, drag the end point, click the start point", "[keyframes-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(380, 1000);
    panel.show();
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // canvas 480x270
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286); // 8px margins -> 1 widget px per canvas px
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0)); // selected
    const std::int64_t last = firstClip(s).duration - 1;
    REQUIRE(last > 10);

    // One click: start and end points at the current position, playhead at the end.
    tc.setPlayhead(0);
    child<QPushButton>(panel, QStringLiteral("prop.createMove"))->click();
    REQUIRE(positionKeyFrames(firstClip(s)) == std::vector<std::int64_t>{0, last});
    CHECK(tc.playhead() == last);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == last && presenter.currentBoxes().size() == 1; }));
    QApplication::processEvents();
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const auto box = presenter.currentBoxes().front();
    const QPointF centre = map.map(QPointF(box.centerX, box.centerY));

    // Both points lie on the object; the one at the playhead (the end) is taken.
    std::int64_t keyFrame = -1;
    REQUIRE(interaction.hitTest(centre, nullptr, &keyFrame) == PreviewInteraction::Hit::PathKey);
    CHECK(keyFrame == last);
    const auto steps = s.history().size();
    REQUIRE(interaction.press(centre, Qt::NoModifier));
    interaction.move(centre + QPointF(25, 0), Qt::NoModifier);
    interaction.move(centre + QPointF(50, 0), Qt::NoModifier);
    interaction.release();
    CHECK(s.history().size() == steps + 1);
    CHECK(valueAt(firstClip(s), param::kX, static_cast<double>(last)) == 200.0); // 50 canvas px = 200 project px
    CHECK(valueAt(firstClip(s), param::kX, 0) == 0.0);                           // the start stays
    CHECK(valueAt(firstClip(s), param::kY, static_cast<double>(last)) == 0.0);

    // Clicking the start point (no drag) jumps there.
    REQUIRE(waitUntil([&] {
        return presenter.currentBoxes().size() == 1 && presenter.currentBoxes().front().centerX == box.centerX + 50;
    }));
    QApplication::processEvents();
    REQUIRE(interaction.hitTest(centre, nullptr, &keyFrame) == PreviewInteraction::Hit::PathKey);
    CHECK(keyFrame == 0);
    REQUIRE(interaction.press(centre, Qt::NoModifier));
    interaction.release();
    CHECK(tc.playhead() == 0);

    // The curve of the segment is chosen in the panel, for X and Y together.
    auto* interp = child<QComboBox>(panel, QStringLiteral("prop.interp"));
    const int easy = interp->findData(static_cast<int>(Interpolation::EaseInOut));
    REQUIRE(easy >= 0);
    emit interp->activated(easy);
    CHECK(animationOf(firstClip(s), param::kX)->find(0)->interp == Interpolation::EaseInOut);
    CHECK(animationOf(firstClip(s), param::kY)->find(0)->interp == Interpolation::EaseInOut);

    // Right click on a point: remove it.
    QMenu menu;
    REQUIRE(interaction.populatePathKeyMenu(menu, centre));
    const auto remove = menu.findChildren<QAction*>(QStringLiteral("path.remove"));
    REQUIRE(remove.size() == 1);
    remove.front()->trigger();
    CHECK(positionKeyFrames(firstClip(s)) == std::vector<std::int64_t>{last});
}
