// 合成モード and テキストの自動スクロール: model, saving, rendering, properties.

#include "AppSession.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/FrameRenderer.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::ui;

namespace {

/// A text object that is one flat colour box (text in the background colour).
void flatBox(AppSession& s, std::size_t track, std::uint32_t argb)
{
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[track].id, 0));
    const auto id = s.timeline().tracks[track].clips.front().id;
    model::TextStyle style = s.timeline().findClip(id)->textStyle;
    style.outline = false;
    style.background = true;
    style.backgroundColor = argb;
    style.color = argb;
    const std::string text = s.timeline().findClip(id)->text;
    REQUIRE(s.editTimeline(QStringLiteral("style"),
                           [&](model::Timeline& tl) { return model::edit::setText(tl, id, text, style); }));
}

const std::uint8_t* centre(const RgbaImage& img)
{
    return img.pixel(img.width / 2, img.height / 2);
}

} // namespace

TEST_CASE("blend mode: edited, saved, rendered", "[blend][blend-ui]")
{
    AppSession s;
    flatBox(s, 0, 0xFF00C000); // green below
    flatBox(s, 1, 0xFFC00000); // red above
    const auto top = s.timeline().tracks[1].clips.front().id;
    FrameRenderer renderer;
    auto renderNow = [&] { return renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), {}); };
    CHECK(centre(renderNow())[0] == 0xC0); // normal: red covers green
    CHECK(centre(renderNow())[1] == 0);

    auto setMode = [&](model::BlendMode m) {
        REQUIRE(s.editTimeline(QStringLiteral("blend"),
                               [&](model::Timeline& tl) { return model::edit::setBlendMode(tl, top, m); }));
    };
    setMode(model::BlendMode::Add);
    CHECK(centre(renderNow())[0] == 0xC0); // red + green = yellow
    CHECK(centre(renderNow())[1] == 0xC0);
    setMode(model::BlendMode::Multiply);
    CHECK(centre(renderNow())[0] == 0);
    CHECK(centre(renderNow())[1] == 0);
    setMode(model::BlendMode::Lighten);
    CHECK(centre(renderNow())[0] == 0xC0);
    CHECK(centre(renderNow())[1] == 0xC0);
    // Outside the boxes the black background stays: black + nothing.
    CHECK(renderNow().pixel(2, 2)[0] == 0);

    // Saved and loaded; normal is not written.
    const std::string json = model::serializeProject(s.project(), {});
    CHECK(json.find("\"formatVersion\": 13") != std::string::npos);
    CHECK(json.find("\"blendMode\": \"lighten\"") != std::string::npos);
    const auto loaded = model::parseProject(json, {});
    INFO(loaded.error);
    REQUIRE(loaded.data);
    CHECK(loaded.data->scenes[0].timeline.findClip(top)->blendMode == model::BlendMode::Lighten);
    std::string bad = json;
    bad.replace(bad.find("\"lighten\""), 9, "\"sparkle\"");
    CHECK_FALSE(model::parseProject(bad, {}).data);

    // 3D objects with a blend mode are drawn too (one by one, not depth sorted).
    REQUIRE(s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        auto r = model::edit::setRenderMode(tl, top, model::RenderMode::Extended);
        return r ? model::edit::setRenderMode(tl, tl.tracks[0].clips.front().id, model::RenderMode::Extended) : r;
    }));
    setMode(model::BlendMode::Add);
    CHECK(centre(renderNow())[0] == 0xC0);
    CHECK(centre(renderNow())[1] == 0xC0);

    // Only visual objects.
    model::Timeline copy = s.timeline();
    model::Clip camera;
    camera.id = Uuid::generate();
    camera.kind = model::ClipKind::Camera;
    camera.start = 1000;
    REQUIRE(model::edit::insertClip(copy, copy.tracks[0].id, camera, {}));
    CHECK_FALSE(model::edit::setBlendMode(copy, camera.id, model::BlendMode::Add));
}

TEST_CASE("properties: blend mode list and auto scroll", "[blend][blend-ui][auto-scroll]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1000);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0));
    QApplication::processEvents();
    auto* blend = panel.findChild<QComboBox*>(QStringLiteral("prop.blendMode"));
    REQUIRE(blend);
    QStringList names;
    for (int i = 0; i < blend->count(); ++i) {
        names << blend->itemText(i);
    }
    CHECK(names == QStringList{QStringLiteral("通常"), QStringLiteral("加算"), QStringLiteral("減算"),
                               QStringLiteral("乗算"), QStringLiteral("スクリーン"), QStringLiteral("オーバーレイ"),
                               QStringLiteral("比較(明)"), QStringLiteral("比較(暗)"), QStringLiteral("輝度"),
                               QStringLiteral("色差"), QStringLiteral("陰影"), QStringLiteral("明暗"),
                               QStringLiteral("差分")});
    blend->setCurrentIndex(3);
    const model::Clip& c = s.timeline().tracks[0].clips.front();
    CHECK(c.blendMode == model::BlendMode::Multiply);
    s.undo();
    QApplication::processEvents();
    CHECK(s.timeline().tracks[0].clips.front().blendMode == model::BlendMode::Normal);
    CHECK(blend->currentIndex() == 0);

    // 自動スクロール: below the frame at the start, centred halfway, above at the end.
    auto* scroll = panel.findChild<QCheckBox*>(QStringLiteral("prop.autoScroll"));
    REQUIRE(scroll);
    scroll->setChecked(true);
    CHECK(s.timeline().tracks[0].clips.front().textStyle.autoScroll);
    const std::int64_t last = s.timeline().tracks[0].clips.front().duration - 1;
    FrameRenderer renderer;
    auto boxAt = [&](std::int64_t f) {
        LayerBoxes boxes;
        (void)renderer.render(render::buildFramePlan(s.project(), f, 480, 270), {}, &boxes);
        REQUIRE(boxes.size() == 1);
        return boxes.front();
    };
    const LayerBox first = boxAt(0);
    CHECK(first.centerY - first.height / 2 >= 270.0 - 1.0); // just below
    const LayerBox middle = boxAt(last / 2);
    CHECK(std::abs(middle.centerY - 135.0) < 3.0);
    const LayerBox end = boxAt(last);
    CHECK(end.centerY + end.height / 2 <= 1.0); // just above
    const auto json = model::serializeProject(s.project(), {});
    CHECK(json.find("\"autoScroll\": true") != std::string::npos);
}

TEST_CASE("visual check of blend modes and auto scroll", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    QTemporaryDir dir;
    // Background: hues left to right, dark to light top to bottom.
    QImage bg(1920, 1080, QImage::Format_RGB32);
    {
        QPainter p(&bg);
        QLinearGradient hue(0, 0, 1920, 0);
        for (int i = 0; i <= 6; ++i) {
            hue.setColorAt(i / 6.0, QColor::fromHsv((i * 60) % 360, 230, 255));
        }
        p.fillRect(bg.rect(), hue);
        QLinearGradient shade(0, 0, 0, 1080);
        shade.setColorAt(0, QColor(0, 0, 0, 200));
        shade.setColorAt(0.5, QColor(0, 0, 0, 0));
        shade.setColorAt(1, QColor(255, 255, 255, 200));
        p.fillRect(bg.rect(), shade);
    }
    const QString bgPath = dir.filePath(QStringLiteral("bg.png"));
    REQUIRE(bg.save(bgPath));
    AppSession s;
    s.importer().importPaths({bgPath});
    QElapsedTimer t;
    t.start();
    while (s.importer().pendingJobs() > 0 && t.elapsed() < 30000) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    auto& tc = s.timelineController();
    REQUIRE(tc.placeAssets({s.library().assets().back().id}, s.timeline().tracks[0].id, 0));
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    const auto id = s.timeline().tracks[1].clips.front().id;
    model::TextStyle style = s.timeline().findClip(id)->textStyle;
    style.fontSize = 260;
    style.color = 0xFFFFFFFF;
    style.outline = false;
    style.background = true;
    style.backgroundColor = 0xFF808080;
    style.backgroundPadding = 60;
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        return model::edit::setText(tl, id, "合成 Blend", style);
    }));
    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    FrameRenderer renderer;
    const QStringList names{QStringLiteral("通常"), QStringLiteral("加算"), QStringLiteral("減算"),
                            QStringLiteral("乗算"), QStringLiteral("スクリーン"), QStringLiteral("オーバーレイ"),
                            QStringLiteral("比較(明)"), QStringLiteral("比較(暗)"), QStringLiteral("輝度"),
                            QStringLiteral("色差"), QStringLiteral("陰影"), QStringLiteral("明暗"),
                            QStringLiteral("差分")};
    QImage sheet(4 * 320, 4 * 200, QImage::Format_RGB32);
    sheet.fill(QColor(30, 30, 34));
    QPainter p(&sheet);
    for (int m = 0; m < model::kBlendModeCount; ++m) {
        REQUIRE(s.editTimeline(QStringLiteral("b"), [&](model::Timeline& tl) {
            return model::edit::setBlendMode(tl, id, static_cast<model::BlendMode>(m));
        }));
        const RgbaImage img = renderer.render(render::buildFramePlan(s.project(), 0, 320, 180), paths);
        const QImage q(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        const int x = (m % 4) * 320;
        const int y = (m / 4) * 200;
        p.drawImage(x, y, q);
        p.setPen(Qt::white);
        p.drawText(QRect(x, y + 180, 320, 20), Qt::AlignCenter, names[m]);
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/blend_modes.png")));

    // Auto scroll: three moments of a credits roll.
    REQUIRE(s.editTimeline(QStringLiteral("b"), [&](model::Timeline& tl) {
        return model::edit::setBlendMode(tl, id, model::BlendMode::Normal);
    }));
    style.fontSize = 72;
    style.background = false;
    style.outline = true;
    style.autoScroll = true;
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        return model::edit::setText(tl, id, "監督\nClaude\n\n編集\nDestiny\n\n音楽\nAviUtl 風", style);
    }));
    const std::int64_t last = s.timeline().findClip(id)->duration - 1;
    QImage roll(3 * 320, 180, QImage::Format_RGB32);
    QPainter r(&roll);
    for (int i = 0; i < 3; ++i) {
        const RgbaImage img =
            renderer.render(render::buildFramePlan(s.project(), last * (i + 1) / 4, 320, 180), paths);
        r.drawImage(i * 320, 0,
                    QImage(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888));
    }
    r.end();
    REQUIRE(roll.save(out + QStringLiteral("/auto_scroll.png")));

    PropertiesPanel panel(s);
    panel.resize(420, 1300);
    panel.show();
    tc.select({id});
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/blend_properties.png")));
}
