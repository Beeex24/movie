// Effect phase 7: effect cache, preview quality, preferences.

#include "AppSession.h"
#include "playback/PlaybackController.h"
#include "preview/FrameRenderer.h"
#include "preview/PreviewPresenter.h"
#include "settings/Preferences.h"
#include "timeline/TimelineController.h"

#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;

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

model::Effect fx(const char* type, double radius)
{
    model::Effect e = model::makeEffect(*model::findEffectInfo(type));
    e.params["radius"] = radius;
    return e;
}

} // namespace

TEST_CASE("effect cache: reused when only the position changes, refreshed when values change", "[cache]")
{
    model::Project p;
    model::Clip a;
    a.id = Uuid::generate();
    a.kind = model::ClipKind::Text;
    a.text = "A";
    a.duration = 30;
    a.effects = {fx(model::effect_type::kBlur, 6)};
    model::Clip b = a;
    b.id = Uuid::generate();
    b.text = "B";
    p.mainScene().timeline.tracks[0].clips = {a};
    p.mainScene().timeline.tracks[1].clips = {b};
    FrameRenderer r;
    const RgbaImage first = r.render(render::buildFramePlan(p, 5, 480, 270), {});
    CHECK(r.effectCacheMisses() == 2);
    CHECK(r.effectCacheHits() == 0);
    // Same frame again: both from the cache, the same picture.
    CHECK(r.render(render::buildFramePlan(p, 5, 480, 270), {}).pixels == first.pixels);
    CHECK(r.effectCacheHits() == 2);
    // A moves: its effect result is still valid (position is not part of it).
    p.mainScene().timeline.tracks[0].clips[0].transform.x = 100;
    const RgbaImage moved = r.render(render::buildFramePlan(p, 5, 480, 270), {});
    CHECK(r.effectCacheHits() == 4);
    CHECK(moved.pixels != first.pixels);
    // Its blur changes: recomputed (and B still reused).
    p.mainScene().timeline.tracks[0].clips[0].effects[0].params["radius"] = 12;
    const RgbaImage changed = r.render(render::buildFramePlan(p, 5, 480, 270), {});
    CHECK(r.effectCacheMisses() == 3);
    CHECK(r.effectCacheHits() == 5);
    // The result is the one a fresh renderer gives.
    FrameRenderer fresh;
    fresh.setEffectCacheLimit(0);
    CHECK(fresh.render(render::buildFramePlan(p, 5, 480, 270), {}).pixels == changed.pixels);
    CHECK(fresh.effectCacheBytes() == 0);
    // Draft quality is part of the key.
    auto plan = render::buildFramePlan(p, 5, 480, 270);
    render::setDraft(plan, true);
    (void)r.render(plan, {});
    CHECK(r.effectCacheMisses() == 5);
    // The memory limit is kept.
    CHECK(r.effectCacheBytes() > 0);
    r.setEffectCacheLimit(1);
    CHECK(r.effectCacheBytes() <= 1);
}

TEST_CASE("preview quality: light while playing, full when stopped; preferences round trip", "[cache][quality]")
{
    AppSession s;
    PreviewPresenter presenter(s);
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    const auto clip = s.timeline().tracks[0].clips[0].id;
    REQUIRE(s.editTimeline(QStringLiteral("fx"), [&](model::Timeline& tl) {
        return model::edit::addEffect(tl, clip, fx(model::effect_type::kRadialBlur, 0), 0);
    }));
    auto draftNow = [&] {
        QApplication::processEvents();
        const auto& plan = presenter.lastRequestedPlan();
        return plan && !plan->layers.empty() && plan->layers[0].effectContext.draft;
    };
    REQUIRE(waitUntil([&] { return presenter.lastRequestedPlan().has_value(); }));
    CHECK_FALSE(draftNow());
    s.playback().play();
    CHECK(waitUntil(draftNow));
    s.playback().pause();
    CHECK(waitUntil([&] { return !draftNow(); }));
    AppSession::RenderSettings rs;
    rs.previewQuality = AppSession::RenderSettings::Quality::Draft;
    s.setRenderSettings(rs);
    CHECK(waitUntil(draftNow));
    rs.previewQuality = AppSession::RenderSettings::Quality::Full;
    s.setRenderSettings(rs);
    s.playback().play();
    QApplication::processEvents();
    CHECK_FALSE(draftNow());
    s.playback().pause();

    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("p.ini")), QSettings::IniFormat);
    Preferences prefs;
    CHECK(prefs.previewQuality == 1);
    CHECK_FALSE(prefs.gpuEffects); // experimental: off unless chosen
    prefs.previewQuality = 2;
    prefs.effectCacheMB = 512;
    prefs.gpuEffects = true;
    prefs.save(settings);
    const Preferences back = Preferences::load(settings);
    CHECK(back == prefs);
    settings.setValue(QStringLiteral("preferences/effectCacheMB"), 999999);
    CHECK(Preferences::load(settings).effectCacheMB == Preferences::kMaxEffectCacheMB);
}
