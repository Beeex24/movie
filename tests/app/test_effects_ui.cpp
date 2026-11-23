#include "../media/TestMedia.h"

#include "AppSession.h"
#include "effects/EffectsPanel.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/PreviewPresenter.h"
#include "timeline/TimelineController.h"

#include "destiny/render/AudioPlan.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QMenu>
#include <QToolButton>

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

model::AssetId importReady(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    return s.library().assets().back().id;
}

template <typename T>
T* child(QWidget& w, const QString& name)
{
    QApplication::processEvents(); // deferred deletion of rebuilt cards
    auto* found = w.findChild<T*>(name);
    INFO(name.toStdString());
    REQUIRE(found);
    return found;
}

QAction* addAction(QWidget& panel, const char* prefix, const char* type)
{
    auto* button = child<QToolButton>(panel, QString::fromLatin1(prefix) + QStringLiteral(".add"));
    for (QAction* a : button->menu()->actions()) {
        if (a->objectName() == QString::fromLatin1(prefix) + QStringLiteral(".add.") + QString::fromLatin1(type)) {
            return a;
        }
    }
    FAIL("no menu entry for " << type);
    return nullptr;
}

const std::vector<model::Effect>& effectsOf(AppSession& s, std::size_t track = 0)
{
    return s.timeline().tracks[track].clips.at(0).effects;
}

} // namespace

TEST_CASE("effects panel: add, edit, reorder, disable, remove with undo", "[effects-ui]")
{
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(360, 900);
    panel.show();
    auto& tc = s.timelineController();
    CHECK_FALSE(panel.visualStack()->clip());

    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0)); // selects the new clip
    REQUIRE(panel.visualStack()->clip());
    CHECK_FALSE(panel.audioStack()->clip());

    // The menu offers visual effects only for a text object.
    auto* addButton = child<QToolButton>(panel, QStringLiteral("fx.add"));
    bool hasVolume = false;
    for (QAction* a : addButton->menu()->actions()) {
        hasVolume = hasVolume || a->objectName().endsWith(QStringLiteral("destiny.volume"));
    }
    CHECK_FALSE(hasVolume);

    const auto steps = s.history().size();
    addAction(panel, "fx", "destiny.blur")->trigger();
    addAction(panel, "fx", "destiny.color")->trigger();
    REQUIRE(effectsOf(s).size() == 2);
    CHECK(effectsOf(s)[0].type == "destiny.blur");
    CHECK(s.history().size() == steps + 2);

    // Parameters: repeated changes of one value are one undo step.
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.radius"))->setValue(20);
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.radius"))->setValue(25);
    CHECK(effectsOf(s)[0].value("radius") == 25.0);
    CHECK(s.history().size() == steps + 3);
    child<QCheckBox>(panel, QStringLiteral("fx.0.fixedSize"))->setChecked(true);
    CHECK(effectsOf(s)[0].value("fixedSize") == 1.0);
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.1.saturation"))->setValue(0);
    CHECK(effectsOf(s)[1].value("saturation") == 0.0);

    // Reorder: colour first.
    child<QToolButton>(panel, QStringLiteral("fx.1.up"))->click();
    CHECK(effectsOf(s)[0].type == "destiny.color");
    CHECK(child<QDoubleSpinBox>(panel, QStringLiteral("fx.1.radius"))->value() == 25.0); // cards follow
    CHECK_FALSE(child<QToolButton>(panel, QStringLiteral("fx.0.up"))->isEnabled());

    child<QCheckBox>(panel, QStringLiteral("fx.0.enabled"))->setChecked(false);
    CHECK_FALSE(effectsOf(s)[0].enabled);

    child<QToolButton>(panel, QStringLiteral("fx.1.remove"))->click();
    REQUIRE(effectsOf(s).size() == 1);
    CHECK(effectsOf(s)[0].type == "destiny.color");

    s.undo(); // remove
    REQUIRE(effectsOf(s).size() == 2);
    CHECK(child<QDoubleSpinBox>(panel, QStringLiteral("fx.1.radius"))->value() == 25.0);
    s.undo(); // disable
    CHECK(effectsOf(s)[0].enabled);

    // Locked track: everything read-only.
    REQUIRE(tc.setTrackLocked(s.timeline().tracks[0].id, true));
    CHECK_FALSE(child<QToolButton>(panel, QStringLiteral("fx.add"))->isEnabled());
    CHECK_FALSE(child<QDoubleSpinBox>(panel, QStringLiteral("fx.1.radius"))->isEnabled());

    tc.clearSelection();
    CHECK_FALSE(panel.visualStack()->clip());
}

TEST_CASE("video with sound shows visual and audio effects; both are rendered", "[effects-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(360, 900);
    panel.show();
    auto& tc = s.timelineController();
    const auto video = importReady(s, "video_ntsc.mp4");
    REQUIRE(tc.placeAssets({video}, s.timeline().tracks[0].id, 0));
    REQUIRE(panel.visualStack()->clip());
    REQUIRE(panel.audioStack()->clip());
    CHECK(child<QToolButton>(panel, QStringLiteral("afx.add"))->isVisible());

    // Audio: a 50% volume effect halves what is mixed.
    addAction(panel, "afx", "destiny.volume")->trigger();
    child<QDoubleSpinBox>(panel, QStringLiteral("afx.0.gain"))->setValue(50);
    const auto plan = render::buildAudioTimeline(s.project());
    REQUIRE(plan.clips.size() == 1);
    CHECK(std::abs(plan.clips[0].gain - 0.5) < 1e-12);

    // Visual: crop changes the drawn object's box in the preview.
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // 480x270 canvas
    tc.setPlayhead(5);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 5 && presenter.currentBoxes().size() == 1; }));
    const auto before = presenter.currentBoxes().front();
    CHECK(std::abs(before.width - 360.0) < 1); // 4:3 fitted: 1440 / 4

    addAction(panel, "fx", "destiny.crop")->trigger();
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.left"))->setValue(400); // project px -> 100 canvas px
    REQUIRE(waitUntil([&] { return std::abs(presenter.currentBoxes().front().width - 260.0) < 1; }));
    const auto after = presenter.currentBoxes().front();
    CHECK(std::abs(after.centerX - (before.centerX + 50.0)) < 1e-6); // the left part is gone
    CHECK(after.height == before.height);
}
