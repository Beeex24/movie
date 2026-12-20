// カスタムオブジェクト: the built-in generators, Lua scripts, rendering in a
// project, the timeline menu and the properties.

#include "AppSession.h"
#include "custom/CustomObjects.h"
#include "custom/LuaCustomObjects.h"
#include "preview/FrameRenderer.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QTemporaryDir>
#include <QThread>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>

using namespace destiny;
using namespace destiny::ui;

namespace {

/// Opaque-ish pixels of an image.
int covered(const RgbaImage& img, int minAlpha = 20)
{
    int n = 0;
    for (std::size_t i = 3; i < img.pixels.size(); i += 4) {
        n += img.pixels[i] >= minAlpha ? 1 : 0;
    }
    return n;
}

RgbaImage generate(const std::string& type, std::int64_t frame, double scale = 0.25,
                   const std::function<void(model::Effect&)>& tweak = {}, const render::GeneratorFrame* base = nullptr)
{
    const model::EffectInfo* info = model::findEffectInfo(type);
    REQUIRE(info);
    model::Effect e = model::makeEffect(*info);
    if (tweak) {
        tweak(e);
    }
    render::GeneratorFrame g = base ? *base : render::GeneratorFrame{};
    g.localFrame = frame;
    g.duration = 300;
    g.fps = 30;
    render::Layer layer;
    layer.kind = render::LayerKind::Generated;
    layer.generator = e;
    layer.generatorFrame = g;
    layer.textScaleX = layer.textScaleY = scale;
    layer.effectContext.seed = 1234;
    return generateLayer(layer);
}

void writeFile(const QString& path, const std::string& text)
{
    std::ofstream out(path.toStdString(), std::ios::binary);
    out << text;
}

} // namespace

TEST_CASE("custom objects: every built-in kind draws", "[custom-objects]")
{
    AppSession s; // registers the built-in ones
    const char* animated[] = {"custom.focusLines", "custom.speedLines", "custom.snow", "custom.rain",
                              "custom.stars",      "custom.clouds",     "custom.water", "custom.randomObjects"};
    const char* all[] = {"custom.focusLines", "custom.speedLines", "custom.counter", "custom.lensFlare",
                         "custom.clouds",     "custom.stars",      "custom.snow",    "custom.rain",
                         "custom.randomObjects", "custom.lineTrail", "custom.fan",     "custom.polygon",
                         "custom.vignette",   "custom.flare",      "custom.water"};
    std::vector<std::string> names;
    for (const auto* info : generatorCatalog()) {
        names.push_back(info->type);
    }
    for (const char* type : all) {
        INFO(type);
        CHECK(std::find(names.begin(), names.end(), type) != names.end());
        const RgbaImage a = generate(type, 30);
        CHECK(a.width > 1);
        CHECK(a.height > 1);
        CHECK(covered(a) > 0);
        // The same frame always looks the same (preview, export).
        CHECK(generate(type, 30).pixels == a.pixels);
    }
    for (const char* type : animated) {
        INFO(type);
        CHECK(generate(type, 30).pixels != generate(type, 45).pixels);
    }
    // Screen-wide kinds are the size of the frame (at the scale).
    const RgbaImage snow = generate("custom.snow", 0, 0.25);
    CHECK(snow.width == 480);
    CHECK(snow.height == 270);
    // Shapes follow their size; the seed changes random kinds.
    const auto small = generate("custom.polygon", 0, 1.0, [](model::Effect& e) { e.params["radius"] = 50; });
    const auto big = generate("custom.polygon", 0, 1.0, [](model::Effect& e) { e.params["radius"] = 200; });
    CHECK(big.width > 3 * small.width);
    CHECK(generate("custom.stars", 0, 0.25, [](model::Effect& e) { e.params["seed"] = 7; }).pixels !=
          generate("custom.stars", 0).pixels);
    // A ring (fan with a width) covers less than the full fan.
    const auto full = generate("custom.fan", 0, 1.0, [](model::Effect& e) { e.params["angle"] = 360; });
    const auto ring = generate("custom.fan", 0, 1.0, [](model::Effect& e) {
        e.params["angle"] = 360;
        e.params["thickness"] = 10;
    });
    CHECK(covered(ring) < covered(full) / 2);
    // Counter: different values, different pictures.
    const auto c1 = generate("custom.counter", 0, 0.5, [](model::Effect& e) { e.params["value"] = 1; });
    const auto c2 = generate("custom.counter", 0, 0.5, [](model::Effect& e) { e.params["value"] = 123456; });
    CHECK(c2.width > c1.width);
    // Unknown kind: an error card instead of nothing.
    render::Layer missing;
    missing.kind = render::LayerKind::Generated;
    missing.generator = model::Effect{};
    missing.generator->type = "script.missing";
    missing.textScaleX = missing.textScaleY = 0.5;
    CHECK(covered(generateLayer(missing)) > 1000);
}

TEST_CASE("custom objects: in a project (plan, trail, camera, rendering)", "[custom-objects]")
{
    AppSession s;
    auto& tc = s.timelineController();
    REQUIRE(tc.addCustomClip(s.timeline().tracks[0].id, 0, "custom.lineTrail"));
    const auto id = s.timeline().tracks[0].clips.front().id;
    CHECK(s.timeline().findClip(id)->name == "ライン(移動軌跡)");
    // Moving right: the trail reaches back to the left.
    REQUIRE(s.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
        auto r = model::edit::setKeyframe(tl, id, model::param::kX, {0, -400.0});
        return r ? model::edit::setKeyframe(tl, id, model::param::kX, {40, 400.0}) : r;
    }));
    const render::FramePlan plan = render::buildFramePlan(s.project(), 20, 480, 270);
    REQUIRE(plan.layers.size() == 1);
    const render::Layer& layer = plan.layers.front();
    CHECK(layer.kind == render::LayerKind::Generated);
    REQUIRE(layer.generatorFrame.trail.size() == 21); // frames 0..20 (length 30)
    CHECK(layer.generatorFrame.trail.front()[0] == -400.0);
    CHECK(layer.generatorFrame.trail.back()[0] == 0.0);
    FrameRenderer renderer;
    LayerBoxes boxes;
    const RgbaImage frame = renderer.render(plan, {}, &boxes);
    REQUIRE(boxes.size() == 1);
    CHECK(boxes.front().width > 90); // 400 project px of trail at 0.25

    // Through the camera: extended + camera -> drawn flat over the canvas.
    REQUIRE(tc.addCameraClip(s.timeline().tracks[1].id, 0));
    REQUIRE(tc.addTrack(model::TrackKind::Video, 2));
    REQUIRE(tc.addCustomClip(s.timeline().tracks[2].id, 0, "custom.randomObjects"));
    const auto objects = s.timeline().tracks[2].clips.front().id;
    REQUIRE(s.editTimeline(QStringLiteral("3d"), [&](model::Timeline& tl) {
        return model::edit::setRenderMode(tl, objects, model::RenderMode::Extended);
    }));
    const render::FramePlan withCam = render::buildFramePlan(s.project(), 10, 480, 270);
    const render::Layer* objLayer = nullptr;
    for (const auto& l : withCam.layers) {
        if (l.clip == objects) {
            objLayer = &l;
        }
    }
    REQUIRE(objLayer);
    CHECK_FALSE(objLayer->space);
    REQUIRE(objLayer->generatorFrame.camera);
    CHECK(objLayer->centerX == 240.0);
    const RgbaImage img = generateLayer(*objLayer);
    CHECK(img.width == 480);
    CHECK(img.height == 270);
    CHECK(covered(img) > 500);
    // The camera turning moves the objects.
    model::CameraSettings cs = s.timeline().tracks[1].clips.front().camera;
    cs.rotationY = 25;
    const auto camId = s.timeline().tracks[1].clips.front().id;
    REQUIRE(s.editTimeline(QStringLiteral("c"), [&](model::Timeline& tl) { return model::edit::setCamera(tl, camId, cs); }));
    const render::FramePlan turned = render::buildFramePlan(s.project(), 10, 480, 270);
    for (const auto& l : turned.layers) {
        if (l.clip == objects) {
            CHECK(generateLayer(l).pixels != img.pixels);
        }
    }
}

TEST_CASE("custom objects: Lua scripts", "[custom-objects][lua]")
{
    AppSession s;
    QTemporaryDir dir;
    writeFile(dir.filePath(QStringLiteral("t_square.lua")), R"(--@name 四角テスト
--@desc テスト用
--@size 200,100
--@track side,一辺,1,200,40,1
--@int count,数,0,10,1
--@check fill,塗る,1
--@color color,色,0xFF0000
--@choice mode,形,1,丸|四角
--@text label,文字,a,b
--@point at,位置,10,-5
function draw(c)
  assert(c.width == 200 and c.height == 100, "size " .. tostring(c.width) .. "x" .. tostring(c.height))
  assert(c.p.label == "a,b", "label " .. tostring(c.p.label))
  assert(c.p.mode == 1, "mode " .. tostring(c.p.mode))
  assert(c.p.at.x == 10, "at")
  assert(c.p.fill == true, "fill")
  assert(c.p.label == "a,b" and c.p.mode == 1 and c.p.at.x == 10 and c.p.fill == true)
  assert(io == nil and os == nil and load == nil and dofile == nil and string.dump == nil)
  c:color(c.p.color)
  c:rect(-c.p.side / 2, -c.p.side / 2, c.p.side, c.p.side, c.p.fill)
end
)");
    writeFile(dir.filePath(QStringLiteral("t_error.lua")), "--@name エラー\nfunction draw(c)\n  error('わざと')\nend\n");
    writeFile(dir.filePath(QStringLiteral("t_loop.lua")), "--@name 無限\nfunction draw(c) while true do end end\n");
    writeFile(dir.filePath(QStringLiteral("t_memory.lua")),
              "--@name メモリ\nfunction draw(c) local t = {} for i = 1, 1e9 do t[i] = ('x'):rep(1000) .. i end end\n");
    writeFile(dir.filePath(QStringLiteral("t_bad.lua")), "--@track x,数,10,1,5\nfunction draw(c) end\n");
    writeFile(dir.filePath(QStringLiteral("t_nodraw.lua")), "--@name 描かない\nx = 1\n");
    const auto report = loadCustomObjectScripts(dir.path().toStdString());
    CHECK(report.loaded.size() == 5);
    REQUIRE(report.errors.size() == 1); // t_bad: min > max
    CHECK(report.errors.front().find("t_bad.lua") != std::string::npos);
    const model::EffectInfo* info = model::findEffectInfo("script.t_square");
    REQUIRE(info);
    CHECK(info->name == "四角テスト");
    CHECK(info->target == model::EffectTarget::Generator);
    REQUIRE(info->params.size() == 7);
    CHECK(info->params[0].type == model::EffectParamType::Number);
    CHECK(info->params[0].decimals == 1);
    CHECK(info->params[1].type == model::EffectParamType::Integer);
    CHECK(info->params[3].defaultValue == static_cast<double>(0xFF0000FFu));
    CHECK(info->params[4].choices == std::vector<std::string>{"丸", "四角"});
    CHECK(info->params[5].defaultText == "a,b");
    CHECK(info->params[6].type == model::EffectParamType::Point);
    // Loading again changes nothing (types stay registered).
    CHECK(loadCustomObjectScripts(dir.path().toStdString()).loaded.empty());

    {
        std::string err;
        const auto file = std::filesystem::path(dir.path().toStdString()) / "t_square.lua";
        std::ifstream in(file);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto header = parseScriptHeader(src, "t_square", &err);
        REQUIRE(header);
        model::Effect e = model::makeEffect(header->info);
        render::GeneratorFrame g;
        const GeneratorInput input{e, g, 1.0, 1.0, 1, false};
        std::string what;
        try {
            (void)runCustomObjectScript(file, *header, input);
        } catch (const std::exception& ex) {
            what = ex.what();
        }
        INFO(what);
        CHECK(what.empty());
    }
    // Drawing: 40 x 40 red square in a 200 x 100 picture (scale 1).
    const RgbaImage img = generate("script.t_square", 0, 1.0);
    CHECK(img.width == 200);
    CHECK(img.height == 100);
    CHECK(std::abs(covered(img, 200) - 1600) < 120);
    CHECK(img.pixel(100, 50)[0] == 255);
    CHECK(img.pixel(100, 50)[1] == 0);
    CHECK(img.pixel(5, 5)[3] == 0);
    // Values come from the object.
    const RgbaImage bigger = generate("script.t_square", 0, 1.0, [](model::Effect& e) { e.params["side"] = 80; });
    CHECK(covered(bigger, 200) > 3 * covered(img, 200));
    // Editing the file takes effect at the next frame.
    QThread::msleep(20);
    writeFile(dir.filePath(QStringLiteral("t_square.lua")),
              "--@size 200,100\n--@track side,一辺,1,200,40,1\nfunction draw(c) c:color(0x00FF00) c:circle(0, 0, 30) end\n");
    {
        std::error_code ec;
        const auto p = std::filesystem::path(dir.filePath(QStringLiteral("t_square.lua")).toStdString());
        std::filesystem::last_write_time(p, std::filesystem::last_write_time(p, ec) + std::chrono::seconds(2), ec);
    }
    const RgbaImage edited = generate("script.t_square", 0, 1.0);
    CHECK(edited.pixel(100, 50)[1] == 255);

    // Errors become an error card (with Lua's message), never a crash or a hang.
    auto runDirect = [&](const char* stem) {
        std::string err;
        const auto file = std::filesystem::path(dir.path().toStdString()) / (std::string(stem) + ".lua");
        std::ifstream in(file);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto header = parseScriptHeader(src, stem, &err);
        REQUIRE(header);
        model::Effect e = model::makeEffect(header->info);
        render::GeneratorFrame g;
        const GeneratorInput input{e, g, 0.25, 0.25, 1, false};
        try {
            (void)runCustomObjectScript(file, *header, input);
        } catch (const std::exception& ex) {
            return std::string(ex.what());
        }
        return std::string();
    };
    CHECK(runDirect("t_error").find("わざと") != std::string::npos);
    CHECK(runDirect("t_error").find("t_error.lua:3") != std::string::npos);
    CHECK(runDirect("t_loop").find("処理が長すぎます") != std::string::npos);
    CHECK(runDirect("t_memory").find("memory") != std::string::npos);
    CHECK(runDirect("t_nodraw").find("draw(c)") != std::string::npos);
    CHECK(covered(generate("script.t_error", 0)) > 1000); // the card

    // Header errors.
    std::string err;
    CHECK_FALSE(parseScriptHeader("--@track a,b,1\n", "x", &err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(parseScriptHeader("--@what\n", "x", &err));
    CHECK_FALSE(parseScriptHeader("--@size 0,10\n", "x", &err));
    CHECK(parseScriptHeader("-- no header at all\nfunction draw(c) end\n", "plain", &err));
}

TEST_CASE("custom objects: properties and timeline", "[custom-objects]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1300);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addCustomClip(s.timeline().tracks[0].id, 0, "custom.focusLines"));
    QApplication::processEvents();
    auto* type = panel.findChild<QComboBox*>(QStringLiteral("prop.custom.type"));
    REQUIRE(type);
    CHECK(type->isVisible());
    CHECK(type->currentText() == QStringLiteral("集中線"));
    CHECK(type->count() >= 15);
    // A value: a slider + box generated from the descriptor, with a keyframe button.
    auto* amount = panel.findChild<QDoubleSpinBox*>(QStringLiteral("custom.amount"));
    REQUIRE(amount);
    amount->setValue(80);
    const auto& clip = s.timeline().tracks[0].clips.front();
    CHECK(clip.generator->value("amount") == 80.0);
    s.undo();
    CHECK(s.timeline().tracks[0].clips.front().generator->value("amount") == 40.0);
    // Another kind.
    const int snow = type->findText(QStringLiteral("雪"));
    REQUIRE(snow >= 0);
    type->setCurrentIndex(snow);
    emit type->activated(snow);
    QApplication::processEvents();
    CHECK(s.timeline().tracks[0].clips.front().generator->type == "custom.snow");
    CHECK(s.timeline().tracks[0].clips.front().name == "雪");
    CHECK(panel.findChild<QDoubleSpinBox*>(QStringLiteral("custom.wind")));
    // Effects and blend modes work on custom objects as on other pictures.
    REQUIRE(s.editTimeline(QStringLiteral("b"), [&](model::Timeline& tl) {
        return model::edit::setBlendMode(tl, s.timeline().tracks[0].clips.front().id, model::BlendMode::Add);
    }));
}

TEST_CASE("custom objects: the example scripts", "[custom-objects][lua]")
{
    AppSession s;
    const auto report = loadCustomObjectScripts(DESTINY_SCRIPTS_DIR);
    INFO(report.errors.size());
    CHECK(report.errors.empty());
    for (const char* type : {"script.spiral", "script.bubbles"}) {
        INFO(type);
        REQUIRE(model::findEffectInfo(type));
        const RgbaImage a = generate(type, 10, 0.5);
        CHECK(covered(a) > 500);
        CHECK(generate(type, 40, 0.5).pixels != a.pixels); // they move
    }
}

TEST_CASE("visual check of custom objects", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    AppSession s;
    (void)loadCustomObjectScripts(DESTINY_SCRIPTS_DIR);
    auto& tc = s.timelineController();
    std::vector<const model::EffectInfo*> kinds = generatorCatalog();
    const int cols = 4;
    const int rows = static_cast<int>((kinds.size() + cols - 1) / cols);
    QImage sheet(cols * 320, rows * 204, QImage::Format_RGB32);
    sheet.fill(QColor(24, 24, 28));
    QPainter p(&sheet);
    FrameRenderer renderer;
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        // One project per kind: a dark blue background picture is not needed, the canvas is black.
        AppSession one;
        auto& t = one.timelineController();
        REQUIRE(t.addCustomClip(one.timeline().tracks[0].id, 0, kinds[i]->type));
        const auto id = one.timeline().tracks[0].clips.front().id;
        if (kinds[i]->type == "custom.lineTrail") {
            REQUIRE(one.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
                auto r = model::edit::setKeyframe(tl, id, model::param::kX, {0, -600.0});
                r = r ? model::edit::setKeyframe(tl, id, model::param::kY, {0, 200.0}) : r;
                r = r ? model::edit::setKeyframe(tl, id, model::param::kX, {45, 300.0}) : r;
                return r ? model::edit::setKeyframe(tl, id, model::param::kY, {45, -250.0}) : r;
            }));
        }
        if (kinds[i]->type == "custom.counter") {
            REQUIRE(one.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
                const auto path = model::param::effect(tl.findClip(id)->generator->id, "value");
                auto r = model::edit::setKeyframe(tl, id, path, {0, 0.0});
                return r ? model::edit::setKeyframe(tl, id, path, {60, 12345.0}) : r;
            }));
        }
        const RgbaImage img = renderer.render(render::buildFramePlan(one.project(), 40, 320, 180), {});
        const QImage q(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        const int x = static_cast<int>(i % cols) * 320;
        const int y = static_cast<int>(i / cols) * 204;
        p.drawImage(x, y, q);
        p.setPen(Qt::white);
        p.drawText(QRect(x, y + 182, 320, 20), Qt::AlignCenter, QString::fromStdString(kinds[i]->name));
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/custom_objects.png")));

    PropertiesPanel panel(s);
    panel.resize(420, 1100);
    panel.show();
    REQUIRE(tc.addCustomClip(s.timeline().tracks[0].id, 0, "custom.focusLines"));
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/custom_properties.png")));
}
