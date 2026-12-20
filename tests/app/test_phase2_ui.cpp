// 追加開発 Phase 2 in the application: handles placed on the image an
// effect receives (コーナーピン, メッシュワープ), and a visual check.

#include "AppSession.h"
#include "preview/FrameRenderer.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Effects.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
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

bool near(const QPointF& a, const QPointF& b, double tol = 0.6)
{
    return std::abs(a.x() - b.x()) <= tol && std::abs(a.y() - b.y()) <= tol;
}

model::ClipId flatBox(AppSession& s, std::size_t track, std::uint32_t argb)
{
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[track].id, 0));
    const auto id = s.timeline().tracks[track].clips.front().id;
    model::TextStyle style = s.timeline().findClip(id)->textStyle;
    style.outline = false;
    style.background = true;
    style.backgroundColor = argb;
    style.color = argb;
    style.fontSize = 160;
    const std::string text = s.timeline().findClip(id)->text;
    REQUIRE(s.editTimeline(QStringLiteral("style"), [&](model::Timeline& tl) { return model::edit::setText(tl, id, text, style); }));
    return id;
}

const PreviewInteraction::EffectPoint* pointOf(const std::vector<PreviewInteraction::EffectPoint>& pts, const char* key)
{
    for (const auto& p : pts) {
        if (p.key == key) {
            return &p;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("corner pin and mesh warp handles sit on the image each effect receives", "[roadmap2-ui]")
{
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // 1 canvas px = 4 project px
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286); // 1 widget px per canvas px
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();
    const auto id = flatBox(s, 0, 0xFF3080E0);
    const model::Effect pin = model::makeEffect(*model::findEffectInfo(et::kCornerPin));
    const model::Effect mesh = model::makeEffect(*model::findEffectInfo(et::kMeshWarp));
    REQUIRE(s.editTimeline(QStringLiteral("fx"), [&](model::Timeline& tl) {
        auto r = model::edit::addEffect(tl, id, pin, 0);
        return r ? model::edit::addEffect(tl, id, mesh, 1) : r;
    }));
    tc.select({id});
    tc.setPlayhead(5);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 5 && presenter.currentBoxes().size() == 1; }));
    const LayerBox box = presenter.currentBoxes().front();
    REQUIRE(box.effectStages.size() == 2);
    auto pts = interaction.effectPoints();
    REQUIRE(pts.size() == 4 + 16);
    const QPointF topLeft(box.centerX - box.width / 2, box.centerY - box.height / 2);
    const QPointF bottomRight(box.centerX + box.width / 2, box.centerY + box.height / 2);
    CHECK(near(pointOf(pts, "topLeft")->canvas, topLeft));
    CHECK(near(pointOf(pts, "bottomRight")->canvas, bottomRight));
    CHECK(near(pointOf(pts, "p00")->canvas, topLeft));
    CHECK(near(pointOf(pts, "p33")->canvas, bottomRight));
    CHECK(near(pointOf(pts, "p11")->canvas, topLeft + QPointF(box.width / 3, box.height / 3)));

    // Drag the top-left corner: the value is the offset in object pixels.
    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF at = map.map(pointOf(pts, "topLeft")->canvas);
    CHECK(interaction.hitTest(at) == PreviewInteraction::Hit::EffectPoint);
    REQUIRE(interaction.press(at, Qt::NoModifier));
    interaction.move(at + QPointF(-10, -5), Qt::NoModifier);
    interaction.release();
    const auto value = [&](const char* key) { return s.timeline().findClip(id)->effects[0].value(key); };
    CHECK(value("topLeft.x") == -40.0);
    CHECK(value("topLeft.y") == -20.0);
    // The picture grew up and left; the corner handle follows the corner, the
    // mesh (after the corner pin) now sits on the grown picture.
    REQUIRE(waitUntil([&] {
        return !presenter.currentBoxes().empty() && presenter.currentBoxes().front().width > box.width + 5;
    }));
    const LayerBox grown = presenter.currentBoxes().front();
    pts = interaction.effectPoints();
    CHECK(near(pointOf(pts, "topLeft")->canvas, topLeft + QPointF(-10, -5)));
    CHECK(near(pointOf(pts, "p00")->canvas, QPointF(grown.centerX - grown.width / 2, grown.centerY - grown.height / 2)));
    CHECK(near(pointOf(pts, "bottomRight")->canvas, bottomRight));

    // Rotated object: the corners turn with it.
    REQUIRE(s.editTimeline(QStringLiteral("r"), [&](model::Timeline& tl) {
        model::Transform t = s.timeline().findClip(id)->transform;
        t.rotation = 90;
        return model::edit::setTransform(tl, id, t);
    }));
    REQUIRE(waitUntil([&] { return presenter.currentBoxes().front().rotation == 90.0; }));
    pts = interaction.effectPoints();
    const LayerBox turned = presenter.currentBoxes().front();
    // (w/2, h/2) from the anchor turned 90° clockwise is (-h/2, w/2).
    CHECK(near(pointOf(pts, "bottomRight")->canvas,
               QPointF(turned.anchorX - box.height / 2, turned.anchorY + box.width / 2)));
}

TEST_CASE("visual check of phase 2", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    // A test picture: sky, a sun, a checker sign and a title.
    QImage src(480, 270, QImage::Format_ARGB32);
    {
        QPainter p(&src);
        QLinearGradient sky(0, 0, 0, 270);
        sky.setColorAt(0, QColor(20, 40, 90));
        sky.setColorAt(1, QColor(200, 110, 80));
        p.fillRect(src.rect(), sky);
        p.setRenderHint(QPainter::Antialiasing);
        QRadialGradient sun(QPointF(360, 80), 30);
        sun.setColorAt(0, QColor(255, 255, 240));
        sun.setColorAt(0.7, QColor(255, 240, 200));
        sun.setColorAt(1, QColor(255, 200, 120, 0));
        p.setBrush(sun);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(360, 80), 30, 30);
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 8; ++x) {
                p.fillRect(60 + x * 20, 120 + y * 20, 20, 20, (x + y) % 2 ? QColor(240, 240, 240) : QColor(40, 40, 40));
            }
        }
        p.setPen(Qt::white);
        QFont f;
        f.setPixelSize(36);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRect(240, 170, 240, 80), Qt::AlignCenter, QStringLiteral("Destiny"));
    }
    const QImage rgba = src.convertToFormat(QImage::Format_RGBA8888);
    RgbaImage base(480, 270);
    for (int y = 0; y < 270; ++y) {
        std::memcpy(base.pixel(0, y), rgba.constScanLine(y), 480 * 4);
    }
    auto toQ = [](const RgbaImage& img) {
        return QImage(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888).copy();
    };
    auto make = [](const char* type, std::initializer_list<std::pair<const char*, double>> v) {
        model::Effect e = model::makeEffect(*model::findEffectInfo(type));
        for (const auto& [k, x] : v) {
            e.params[k] = x;
        }
        return e;
    };
    double ms = 0;
    auto apply = [&](const RgbaImage& img, std::vector<model::Effect> fx) {
        render::EffectedImage e;
        e.image = img;
        QElapsedTimer t;
        t.start();
        render::applyVideoEffects(e, fx, {});
        ms = static_cast<double>(t.nsecsElapsed()) / 1e6;
        return e.image;
    };
    model::Effect mesh = make(et::kMeshWarp, {{"p11.x", 40}, {"p11.y", 30}, {"p12.y", -30}, {"p21.x", -30}, {"p22.x", 30}, {"p22.y", 20}});
    struct Cell {
        QString name;
        RgbaImage img;
        double ms;
    };
    std::vector<Cell> cells;
    auto add = [&](const QString& name, const RgbaImage& img, std::vector<model::Effect> fx) {
        const RgbaImage r = apply(img, std::move(fx));
        cells.push_back({name, r, ms});
    };
    cells.push_back({QStringLiteral("元の絵"), base, 0});
    add(QStringLiteral("コーナーピン"), base,
        {make(et::kCornerPin, {{"topLeft.x", 60}, {"topLeft.y", 30}, {"bottomLeft.x", 20}, {"bottomLeft.y", -10}, {"topRight.y", -20}})});
    add(QStringLiteral("メッシュワープ"), base, {mesh});
    add(QStringLiteral("ベジェワープ（旗のように）"), base,
        {make(et::kBezierWarp, {{"topLeftTangent.y", -40}, {"topRightTangent.y", 40}, {"bottomLeftTangent.y", -40},
                                {"bottomRightTangent.y", 40}, {"rightTopTangent.x", 20}})});
    add(QStringLiteral("タービュレントディスプレイス（固定なし）"), base, {make(et::kTurbulentDisplace, {{"amount", 20}, {"size", 60}, {"complexity", 2}, {"pin", 0}})});
    add(QStringLiteral("タービュレント（ねじれ・辺を固定）"), base,
        {make(et::kTurbulentDisplace, {{"type", 3}, {"amount", 30}, {"size", 80}, {"pin", 1}})});
    add(QStringLiteral("レンズフレア（50-300mm）"), base, {make(et::kLensFlare, {{"center.x", 120}, {"center.y", -55}})});
    add(QStringLiteral("レンズフレア（35mm）"), base, {make(et::kLensFlare, {{"center.x", 120}, {"center.y", -55}, {"kind", 1}})});
    add(QStringLiteral("レンズフレア（105mm）"), base, {make(et::kLensFlare, {{"center.x", 120}, {"center.y", -55}, {"kind", 2}})});
    add(QStringLiteral("ブルーム"), base, {make(et::kBloom, {{"threshold", 60}, {"radius", 50}, {"intensity", 150}})});
    add(QStringLiteral("色収差（放射状）"), base, {make(et::kChromaticAberration, {{"amount", 8}})});
    const RgbaImage plate(480, 270, 128, 128, 128, 255);
    add(QStringLiteral("フラクタルノイズ（基本）"), plate, {make(et::kFractalNoise, {{"size", 120}})});
    add(QStringLiteral("フラクタルノイズ（乱気流・色付け）"), plate,
        {make(et::kFractalNoise, {{"fractalType", 1}, {"size", 160}, {"colorDark", double(0x100830FFu)}, {"colorBright", double(0xFFB060FFu)}})});
    add(QStringLiteral("フラクタルノイズ（鋭い乱気流）"), plate,
        {make(et::kFractalNoise, {{"fractalType", 2}, {"size", 140}, {"colorDark", double(0x001020FFu)}, {"colorBright", double(0x80E0FFFFu)}})});
    add(QStringLiteral("フラクタルノイズ（ブロック）＋元の絵にオーバーレイ"), base,
        {make(et::kFractalNoise, {{"noiseType", 0}, {"size", 40}, {"complexity", 3}, {"blend", 3}, {"opacity", 70}})});
    const int cols = 3;
    const int cw = 480, chh = 270;
    QImage sheet(cols * cw, static_cast<int>((cells.size() + cols - 1) / cols) * (chh + 30), QImage::Format_RGB32);
    sheet.fill(QColor(24, 24, 28));
    QPainter p(&sheet);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const int x = static_cast<int>(i % cols) * cw;
        const int y = static_cast<int>(i / cols) * (chh + 30);
        for (int yy = 0; yy < chh; yy += 16) {
            for (int xx = 0; xx < cw; xx += 16) {
                p.fillRect(x + xx, y + yy, 16, 16, ((xx + yy) / 16) % 2 ? QColor(90, 90, 96) : QColor(60, 60, 66));
            }
        }
        const QImage q = toQ(cells[i].img);
        const QSize fit = q.size().scaled(cw, chh, Qt::KeepAspectRatio).boundedTo(q.size());
        p.drawImage(QRect(x + (cw - fit.width()) / 2, y + (chh - fit.height()) / 2, fit.width(), fit.height()), q);
        p.setPen(Qt::white);
        const QString label = cells[i].ms > 0 ? cells[i].name + QStringLiteral("  %1 ms").arg(cells[i].ms, 0, 'f', 0) : cells[i].name;
        p.drawText(QRect(x, y + chh + 2, cw, 26), Qt::AlignCenter, label);
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/phase2_effects.png")));
}
