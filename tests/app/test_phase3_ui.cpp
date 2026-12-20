// 追加開発 Phase 3 in the application: shape objects (drawing, path
// handles), Null objects in the preview, dragging a child of a turned
// parent, the 親子関係・パス properties, the expression dialog.

#include "AppSession.h"
#include "custom/CustomObjects.h"
#include "custom/ShapeObject.h"
#include "keyframes/ExpressionDialog.h"
#include "keyframes/KeyframeButton.h"
#include "preview/FrameRenderer.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "properties/LinkProperties.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Placement.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QImage>
#include <QMenu>
#include <QPainter>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
using Catch::Approx;
namespace et = model::effect_type;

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

render::GeneratorFrame frame()
{
    render::GeneratorFrame f;
    f.fps = 30;
    return f;
}

RgbaImage drawShape(const model::Effect& v, double scale = 1.0)
{
    const render::GeneratorFrame f = frame();
    const GeneratorInput in{v, f, scale, scale, 7, false};
    return drawShapeObject(in);
}

const std::uint8_t* centre(const RgbaImage& img, int dx = 0, int dy = 0)
{
    return img.pixel(img.width / 2 + dx, img.height / 2 + dy);
}

model::Effect shapeValues(std::initializer_list<std::pair<const char*, double>> values)
{
    registerBuiltinCustomObjects();
    model::Effect e = model::makeEffect(*model::findEffectInfo(et::kShape));
    for (const auto& [k, v] : values) {
        e.params[k] = v;
    }
    return e;
}

} // namespace

TEST_CASE("shape objects: fill, stroke, trimming, repeater", "[roadmap3-ui]")
{
    // Default: a 400 x 300 blue rectangle.
    const RgbaImage rect = drawShape(shapeValues({}));
    CHECK(rect.width >= 400);
    CHECK(rect.width <= 410);
    CHECK(rect.height >= 300);
    CHECK(centre(rect)[3] == 255);
    CHECK(centre(rect)[2] > 200); // the fill colour 3A8EE6
    CHECK(rect.pixel(1, 1)[3] == 0);
    // Stroke only, trimmed to the first half (top centre -> right -> bottom centre).
    const RgbaImage half = drawShape(shapeValues({{"fill", 0}, {"stroke", 1}, {"strokeWidth", 10}, {"trimEnd", 50}}));
    const int cx = half.width / 2, cy = half.height / 2;
    CHECK(centre(half)[3] == 0);                     // hollow
    CHECK(half.pixel(cx + 199, cy)[3] > 200);        // the right edge is drawn
    CHECK(half.pixel(cx - 199, cy)[3] == 0);         // the left edge is not
    // Repeater: 3 copies 300 px apart widen the picture; the last ones fade.
    const RgbaImage rep = drawShape(shapeValues({{"copies", 3}, {"repeatX", 500}, {"repeatOpacityEnd", 20}}));
    CHECK(rep.width > 2 * 1000);
    const int rx = rep.width / 2, ry = rep.height / 2;
    CHECK(rep.pixel(rx, ry)[3] == 255);           // the original
    CHECK(rep.pixel(rx + 1000, ry)[3] < 80);     // copy 2 at 20 %
    CHECK(rep.pixel(rx + 1000, ry)[3] > 20);
    // Scale: twice the pixels at twice the scale.
    CHECK(drawShape(shapeValues({}), 2.0).width >= 800);
    // Star, polygon, ellipse, a path all draw something.
    for (int kind = 1; kind <= 4; ++kind) {
        const RgbaImage img = drawShape(shapeValues({{"shape", kind}, {"stroke", 1}}));
        int opaque = 0;
        for (std::size_t i = 3; i < img.pixels.size(); i += 4) {
            opaque += img.pixels[i] > 128 ? 1 : 0;
        }
        INFO(kind);
        CHECK(opaque > 500);
    }
}

TEST_CASE("shape path points, null objects and a turned parent in the preview", "[roadmap3-ui]")
{
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // 1 canvas px = 4 project px
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286);
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();
    REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    REQUIRE(tc.addTrack(model::TrackKind::Video, 0));

    // A path shape shows its 4 points; the rectangle none.
    REQUIRE(tc.addCustomClip(s.timeline().tracks[0].id, 0, et::kShape));
    const auto shapeId = s.timeline().tracks[0].clips.front().id;
    tc.select({shapeId});
    tc.setPlayhead(1);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 1 && presenter.currentBoxes().size() == 1; }));
    CHECK(interaction.effectPoints().empty());
    REQUIRE(s.editTimeline(QStringLiteral("p"), [&](model::Timeline& tl) {
        return model::edit::setGeneratorParam(tl, shapeId, "shape", 4);
    }));
    REQUIRE(waitUntil([&] { return interaction.effectPoints().size() == 4; }));
    const auto box = presenter.currentBoxes().front();
    // p1 is at (-300, 80) project px = (-75, 20) canvas px from the object.
    CHECK(std::abs(interaction.effectPoints()[0].canvas.x() - (box.anchorX - 75)) < 0.6);
    CHECK(std::abs(interaction.effectPoints()[0].canvas.y() - (box.anchorY + 20)) < 0.6);

    // A Null object: a box that draws nothing, picked and moved like others.
    REQUIRE(tc.addNullClip(s.timeline().tracks[1].id, 0));
    const auto nullId = s.timeline().tracks[1].clips.front().id;
    CHECK(s.timeline().findClip(nullId)->kind == model::ClipKind::Null);
    REQUIRE(s.editTimeline(QStringLiteral("r"), [&](model::Timeline& tl) {
        model::Transform t;
        t.rotation = 90;
        return model::edit::setTransform(tl, nullId, t);
    }));
    REQUIRE(tc.addTextClip(s.timeline().tracks[2].id, 0));
    const auto child = s.timeline().tracks[2].clips.front().id;
    REQUIRE(s.editTimeline(QStringLiteral("p"), [&](model::Timeline& tl) {
        model::Transform t = tl.findClip(child)->transform;
        t.x = 160; // away from the Null object's marker (on screen: below it)
        auto r = model::edit::setTransform(tl, child, t);
        return r ? model::edit::setParent(tl, child, nullId) : r;
    }));
    tc.select({child});
    REQUIRE(waitUntil([&] {
        const auto& b = presenter.currentBoxes();
        return std::any_of(b.begin(), b.end(), [&](const LayerBox& x) { return x.null && x.clip == nullId; }) &&
               std::any_of(b.begin(), b.end(), [&](const LayerBox& x) { return x.clip == child && x.rotation == 90.0; });
    }));
    LayerBox childBox;
    for (const auto& b : presenter.currentBoxes()) {
        if (b.clip == child) {
            childBox = b;
        }
    }
    // Drag the child 10 canvas px right: in the parent's (turned 90°) axes that is -Y.
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF at = map.map(QPointF(childBox.centerX, childBox.centerY));
    REQUIRE(interaction.hitTest(at) == PreviewInteraction::Hit::Body);
    REQUIRE(interaction.press(at, Qt::NoModifier));
    interaction.move(at + QPointF(10, 0), Qt::NoModifier);
    interaction.release();
    const model::Transform moved = s.timeline().findClip(child)->transform;
    CHECK(moved.x == Approx(160.0));
    CHECK(moved.y == Approx(-40.0));
    // On screen it went where the mouse went.
    REQUIRE(waitUntil([&] {
        for (const auto& b : presenter.currentBoxes()) {
            if (b.clip == child) {
                return std::abs(b.centerX - (childBox.centerX + 10)) < 0.6;
            }
        }
        return false;
    }));
}

TEST_CASE("parent and path in the properties; the expression dialog", "[roadmap3-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1600);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    REQUIRE(tc.addNullClip(s.timeline().tracks[0].id, 0));
    const auto nullId = s.timeline().tracks[0].clips.front().id;
    REQUIRE(tc.addCustomClip(s.timeline().tracks[1].id, 0, et::kShape));
    const auto shapeId = s.timeline().tracks[1].clips.front().id;
    REQUIRE(tc.addTextClip(s.timeline().tracks[2].id, 0));
    const auto text = s.timeline().tracks[2].clips.front().id;
    tc.select({text});
    QApplication::processEvents();
    auto* parent = panel.findChild<QComboBox*>(QStringLiteral("prop.parent"));
    auto* path = panel.findChild<QComboBox*>(QStringLiteral("prop.followPath"));
    auto* progress = panel.findChild<QDoubleSpinBox*>(QStringLiteral("prop.pathProgress"));
    auto* orient = panel.findChild<QCheckBox*>(QStringLiteral("prop.pathOrient"));
    REQUIRE(parent);
    REQUIRE(path);
    REQUIRE(progress);
    REQUIRE(orient);
    CHECK(parent->count() == 3);   // なし, the Null object, the shape
    CHECK(path->count() == 2);     // なし, the shape
    CHECK_FALSE(progress->isEnabled());
    parent->setCurrentIndex(parent->findData(QString::fromStdString(nullId.toString())));
    CHECK(s.timeline().findClip(text)->parent == nullId);
    // The Null object cannot take its child as its parent.
    tc.select({nullId});
    QApplication::processEvents();
    CHECK(parent->findData(QString::fromStdString(text.toString())) < 0);
    tc.select({text});
    QApplication::processEvents();
    path->setCurrentIndex(1);
    CHECK(s.timeline().findClip(text)->pathFollow.path == shapeId);
    QApplication::processEvents();
    CHECK(progress->isEnabled());
    CHECK_FALSE(parent->isEnabled()); // on a path the parent is not used
    progress->setValue(30);
    CHECK(s.timeline().findClip(text)->pathFollow.progress == Approx(30.0));
    orient->setChecked(true);
    CHECK(s.timeline().findClip(text)->pathFollow.orient);
    s.undo();
    CHECK_FALSE(s.timeline().findClip(text)->pathFollow.orient);

    // Expressions: the keyframe button's menu and the dialog.
    KeyframeButton key(s);
    key.setTarget(text, model::param::kRotation);
    QMenu menu;
    key.populateMenu(menu);
    QAction* add = menu.findChild<QAction*>(QStringLiteral("key.expression"));
    REQUIRE(add);
    CHECK_FALSE(menu.findChild<QAction*>(QStringLiteral("key.removeExpression"))->isEnabled());
    tc.setPlayhead(15);
    ExpressionDialog dialog(s, text, model::param::kRotation);
    dialog.setCode(QStringLiteral("time * 90"));
    CHECK(dialog.status().contains(QStringLiteral("45")));
    dialog.setCode(QStringLiteral("time *"));
    CHECK(dialog.status().startsWith(QStringLiteral("エラー")));
    dialog.setCode(QStringLiteral("time * 90"));
    REQUIRE(dialog.apply());
    CHECK(s.timeline().findClip(text)->expressions.at(model::param::kRotation) == "time * 90");
    CHECK(key.hasExpression());
    // The rendered placement follows the expression.
    const auto plan = render::buildFramePlan(s.project(), 15, 480, 270);
    bool turned = false;
    for (const auto& l : plan.layers) {
        turned = turned || (l.clip == text && std::abs(l.rotation - 45.0) < 1e-6);
    }
    CHECK(turned);
    s.undo();
    CHECK(s.timeline().findClip(text)->expressions.empty());
}

TEST_CASE("visual check of phase 3", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    AppSession s;
    auto& tc = s.timelineController();
    for (int i = 0; i < 6; ++i) {
        REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    }
    auto tracks = [&](std::size_t i) { return s.timeline().tracks[i].id; };
    auto lastClip = [&](std::size_t i) { return s.timeline().tracks[i].clips.back().id; };
    auto set = [&](const model::ClipId& id, const std::function<model::EditResult(model::Timeline&)>& fn) {
        REQUIRE(s.editTimeline(QStringLiteral("v"), fn));
        (void)id;
    };
    // 1. A path (smooth, stroked, trimmed by keyframes) with a star following it.
    REQUIRE(tc.addCustomClip(tracks(0), 0, et::kShape));
    const auto path = lastClip(0);
    const auto gen = s.timeline().findClip(path)->generator->id;
    set(path, [&](model::Timeline& tl) {
        for (const auto& [k, v] : std::initializer_list<std::pair<const char*, double>>{
                 {"shape", 4}, {"fill", 0}, {"stroke", 1}, {"strokeWidth", 14}, {"strokeColor", double(0xFFD24AFFu)},
                 {"vertices", 5}, {"p1.x", -800}, {"p1.y", 250}, {"p2.x", -400}, {"p2.y", -250}, {"p3.x", 0},
                 {"p3.y", 200}, {"p4.x", 400}, {"p4.y", -250}, {"p5.x", 800}, {"p5.y", 150}, {"dash", 40}, {"gap", 24}}) {
            if (auto r = model::edit::setGeneratorParam(tl, path, k, v); !r) {
                return r;
            }
        }
        auto r = model::edit::setKeyframe(tl, path, model::param::effect(gen, "trimEnd"), {0, 0.0});
        return r ? model::edit::setKeyframe(tl, path, model::param::effect(gen, "trimEnd"), {60, 100.0}) : r;
    });
    REQUIRE(tc.addCustomClip(tracks(1), 0, et::kShape));
    const auto star = lastClip(1);
    set(star, [&](model::Timeline& tl) {
        for (const auto& [k, v] : std::initializer_list<std::pair<const char*, double>>{
                 {"shape", 3}, {"radius", 60}, {"fillColor", double(0xFF5A7AFFu)}, {"stroke", 1}, {"strokeWidth", 6}}) {
            if (auto r = model::edit::setGeneratorParam(tl, star, k, v); !r) {
                return r;
            }
        }
        model::PathFollow f;
        f.path = path;
        f.orient = true;
        auto r = model::edit::setPathFollow(tl, star, f);
        r = r ? model::edit::setKeyframe(tl, star, model::param::kPathProgress, {0, 0.0}) : r;
        return r ? model::edit::setKeyframe(tl, star, model::param::kPathProgress, {60, 100.0}) : r;
    });
    // 2. A Null object turning (expression) with two children: a repeated circle ring and a text.
    REQUIRE(tc.addNullClip(tracks(2), 0));
    const auto null = lastClip(2);
    set(null, [&](model::Timeline& tl) {
        model::Transform t;
        t.x = 450;
        t.y = 220;
        auto r = model::edit::setTransform(tl, null, t);
        return r ? model::edit::setExpression(tl, null, model::param::kRotation, "time * 60") : r;
    });
    REQUIRE(tc.addCustomClip(tracks(3), 0, et::kShape));
    const auto ring = lastClip(3);
    set(ring, [&](model::Timeline& tl) {
        for (const auto& [k, v] : std::initializer_list<std::pair<const char*, double>>{
                 {"shape", 1}, {"width", 40}, {"height", 40}, {"fillColor", double(0x4EC9B0FFu)}, {"copies", 12},
                 {"repeatX", 110}, {"repeatY", 0}, {"repeatRotation", 30}, {"repeatOpacityEnd", 15}}) {
            if (auto r = model::edit::setGeneratorParam(tl, ring, k, v); !r) {
                return r;
            }
        }
        // Turn-then-move steps put the 12 copies on a circle.
        model::Transform t;
        t.x = -55;
        t.y = -205;
        auto r = model::edit::setTransform(tl, ring, t);
        r = r ? model::edit::setParent(tl, ring, null) : r;
        return r;
    });
    REQUIRE(tc.addTextClip(tracks(4), 0));
    const auto label = lastClip(4);
    set(label, [&](model::Timeline& tl) {
        model::Transform t;
        t.x = 0;
        t.y = -220;
        auto r = model::edit::setTransform(tl, label, t);
        r = r ? model::edit::setParent(tl, label, null) : r;
        return r ? model::edit::setExpression(tl, label, model::param::kScaleX, "1 + 0.15 * sin(time * 6)") : r;
    });
    // 3. A wiggling rounded rectangle.
    REQUIRE(tc.addCustomClip(tracks(5), 0, et::kShape));
    const auto box = lastClip(5);
    set(box, [&](model::Timeline& tl) {
        model::Transform t;
        t.x = -550;
        t.y = 250;
        auto r = model::edit::setTransform(tl, box, t);
        for (const auto& [k, v] : std::initializer_list<std::pair<const char*, double>>{
                 {"width", 260}, {"height", 160}, {"roundness", 40}, {"fillColor", double(0x7A5AF8FFu)}}) {
            r = r ? model::edit::setGeneratorParam(tl, box, k, v) : r;
        }
        r = r ? model::edit::setExpression(tl, box, model::param::kX, "wiggle(3, 40)") : r;
        return r ? model::edit::setExpression(tl, box, model::param::kRotation, "wiggle(2, 15)") : r;
    });
    FrameRenderer renderer;
    QImage sheet(3 * 640, 360 + 30, QImage::Format_RGB32);
    sheet.fill(QColor(24, 24, 28));
    QPainter p(&sheet);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const std::int64_t frames[] = {12, 30, 52};
    for (int i = 0; i < 3; ++i) {
        const auto plan = render::buildFramePlan(s.project(), frames[i], 960, 540);
        const RgbaImage img = renderer.render(plan, {});
        QImage q(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        QImage bg(img.width, img.height, QImage::Format_RGB32);
        bg.fill(QColor(30, 34, 44));
        QPainter b(&bg);
        b.drawImage(0, 0, q);
        b.end();
        p.drawImage(QRect(i * 640, 0, 640, 360), bg);
        p.setPen(Qt::white);
        p.drawText(QRect(i * 640, 362, 640, 26), Qt::AlignCenter,
                   QStringLiteral("フレーム %1（トリミング・パスに沿って移動・Null の回転・wiggle）").arg(frames[i]));
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/phase3_scene.png")));

    // The properties of the star (on the path) and the expression dialog.
    PropertiesPanel panel(s);
    panel.resize(420, 1500);
    tc.select({star});
    tc.setPlayhead(30);
    panel.show();
    QApplication::processEvents();
    auto* group = panel.findChild<LinkProperties*>();
    REQUIRE(group);
    REQUIRE(group->grab().save(out + QStringLiteral("/phase3_link_properties.png")));
    ExpressionDialog dialog(s, box, model::param::kX);
    dialog.resize(560, 320);
    dialog.show();
    QApplication::processEvents();
    REQUIRE(dialog.grab().save(out + QStringLiteral("/phase3_expression_dialog.png")));
}
