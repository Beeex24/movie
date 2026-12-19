#include "AppSession.h"
#include "effects/EffectsPanel.h"
#include "keyframes/KeyframeButton.h"
#include "keyframes/MotionButton.h"
#include "preview/PreviewPresenter.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"

#include <QAction>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QMenu>
#include <QSpinBox>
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
    // Effects are in category sub-menus.
    QAction* blurAction = add->menu()->findChild<QAction*>(QStringLiteral("fx.add.destiny.blur"));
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

TEST_CASE("properties panel: motion button (motion modes)", "[keyframes-ui][motion]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1000);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 10));
    const ClipId id = firstClip(s).id;
    const std::int64_t duration = firstClip(s).duration;

    auto* xMotion = child<MotionButton>(panel, QStringLiteral("key.transform.x.motion"));
    auto* yKey = child<KeyframeButton>(panel, QStringLiteral("key.transform.y"));
    auto xKey = [](PropertiesPanel& p) { return p.findChild<KeyframeButton*>(QStringLiteral("key.transform.x")); };
    CHECK(xMotion->text() == QStringLiteral("移動無し"));
    auto pick = [&](const char* name) {
        QMenu menu;
        xMotion->populateMenu(menu);
        const auto actions = menu.findChildren<QAction*>(QString::fromLatin1(name));
        REQUIRE(actions.size() == 1);
        REQUIRE(actions.front()->isEnabled());
        actions.front()->trigger();
    };
    {
        QMenu menu;
        xMotion->populateMenu(menu);
        // AviUtl's list, in its order.
        QStringList names;
        for (QAction* a : menu.actions()) {
            if (!a->isSeparator()) {
                names << a->text();
            }
        }
        CHECK(names.mid(0, 11) == QStringList{QStringLiteral("移動無し"), QStringLiteral("直線移動"),
                                              QStringLiteral("加減速移動"), QStringLiteral("曲線移動"),
                                              QStringLiteral("瞬間移動"), QStringLiteral("中間点無視"),
                                              QStringLiteral("移動量指定"), QStringLiteral("ランダム移動"),
                                              QStringLiteral("反復移動"), QStringLiteral("補間移動"),
                                              QStringLiteral("回転")});
        CHECK_FALSE(menu.findChild<QAction*>(QStringLiteral("motion.rotate"))->isEnabled()); // X is no angle
        CHECK_FALSE(menu.findChild<QAction*>(QStringLiteral("motion.accelerate"))->isEnabled());
    }
    // Choosing 直線移動 starts a point-to-point move over the whole object.
    pick("motion.linear");
    const Animation* a = animationOf(firstClip(s), param::kX);
    REQUIRE(a);
    CHECK(a->motion.mode == MotionMode::Linear);
    CHECK(a->keys.size() == 2);
    CHECK(a->keys.back().frame == duration - 1);
    QApplication::processEvents();
    CHECK(xMotion->text() == QStringLiteral("直線"));
    pick("motion.decelerate");
    CHECK(animationOf(firstClip(s), param::kX)->motion.decelerate);
    CHECK(xMotion->text() == QStringLiteral("直線-"));
    // Single keyframe curves are off while a mode applies.
    {
        tc.setPlayhead(10);
        QMenu menu;
        xKey(panel)->populateMenu(menu);
        const QMenu* curves = menu.actions().front()->menu();
        REQUIRE(curves);
        CHECK_FALSE(curves->isEnabled());
        CHECK(curves->title().contains(QStringLiteral("キーフレームごと")));
    }
    s.undo();
    CHECK_FALSE(animationOf(firstClip(s), param::kX)->motion.decelerate);

    // Y joins X's motion when it starts moving; 補間移動 on X switches both.
    tc.setPlayhead(10);
    yKey->toggle();
    CHECK(animationOf(firstClip(s), param::kY)->motion.mode == MotionMode::Linear);
    pick("motion.interpolated");
    CHECK(animationOf(firstClip(s), param::kY)->motion.mode == MotionMode::Interpolated);

    // Settings: 反復移動 enables 設定….
    pick("motion.repeat");
    {
        QMenu menu;
        xMotion->populateMenu(menu);
        CHECK(menu.findChild<QAction*>(QStringLiteral("motion.settings"))->isEnabled());
    }
    Motion m = animationOf(firstClip(s), param::kX)->motion;
    MotionDialog dialog(m, 30.0);
    CHECK(dialog.findChild<QSpinBox*>(QStringLiteral("motion.interval")));
    m.interval = 7;
    xMotion->apply(m);
    CHECK(animationOf(firstClip(s), param::kX)->motion.interval == 7);

    // 移動無し: fixed at the value shown.
    pick("motion.none");
    CHECK_FALSE(animationOf(firstClip(s), param::kX));
    CHECK(xMotion->text() == QStringLiteral("移動無し"));
    (void)id;
}
