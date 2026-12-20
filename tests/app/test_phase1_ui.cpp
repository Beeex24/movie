// 追加開発 Phase 1 in the application: track mattes in a project, the curve
// editor and the file field of effect settings, the properties.

#include "AppSession.h"
#include "effects/CurveWidget.h"
#include "effects/ParamEditors.h"
#include "preview/FrameRenderer.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/EffectChain.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Effects.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QFormLayout>
#include <QImage>
#include <QPainter>
#include <QRadialGradient>

#include <cstring>
#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;

namespace {

/// Text object that is one flat colour box.
model::ClipId flatBox(AppSession& s, std::size_t track, std::uint32_t argb, double x = 0, double fontSize = 120)
{
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[track].id, 0));
    const auto id = s.timeline().tracks[track].clips.front().id;
    model::TextStyle style = s.timeline().findClip(id)->textStyle;
    style.outline = false;
    style.background = true;
    style.backgroundColor = argb;
    style.color = argb;
    style.fontSize = fontSize;
    const std::string text = s.timeline().findClip(id)->text;
    REQUIRE(s.editTimeline(QStringLiteral("style"), [&](model::Timeline& tl) {
        auto r = model::edit::setText(tl, id, text, style);
        return r ? model::edit::setValueAt(tl, id, model::param::kX, 0, x) : r;
    }));
    return id;
}

void click(QWidget* w, QPointF at, Qt::MouseButton button = Qt::LeftButton)
{
    QMouseEvent press(QEvent::MouseButtonPress, at, w->mapToGlobal(at), button, button, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), button, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &release);
}

} // namespace

TEST_CASE("track matte in a project", "[phase1-ui]")
{
    AppSession s;
    // Track 0: the matte, a white box on the left half; track 1: a red box over all.
    const auto matte = flatBox(s, 0, 0xFFFFFFFF, -300, 200);
    const auto red = flatBox(s, 1, 0xFFFF0000, 0, 700);
    FrameRenderer renderer;
    auto frame = [&] { return renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), {}); };
    // Without a matte: both drawn, red on top.
    CHECK(render::buildFramePlan(s.project(), 0, 480, 270).layers.size() == 2);
    const RgbaImage plain = frame();
    const int matteX = 240 - 75; // the matte box centre (x -300 at scale 0.25)
    CHECK(plain.pixel(matteX, 135)[0] == 255);
    CHECK(plain.pixel(330, 135)[0] == 255);

    auto setMatte = [&](model::TrackMatte m, bool keep) {
        REQUIRE(s.editTimeline(QStringLiteral("m"),
                               [&](model::Timeline& tl) { return model::edit::setTrackMatte(tl, red, m, keep); }));
    };
    setMatte(model::TrackMatte::Alpha, false);
    const render::FramePlan plan = render::buildFramePlan(s.project(), 0, 480, 270);
    REQUIRE(plan.layers.size() == 1); // the matte is not drawn itself
    CHECK(plan.layers.front().clip == red);
    REQUIRE(plan.layers.front().matteSource.size() == 1);
    CHECK(plan.layers.front().matteSource.front().clip == matte);
    const RgbaImage alpha = frame();
    CHECK(alpha.pixel(matteX, 135)[0] == 255); // red inside the matte's shape
    CHECK(alpha.pixel(330, 135)[0] == 0);      // nothing outside (black background)
    setMatte(model::TrackMatte::AlphaInverted, false);
    const RgbaImage inverted = frame();
    CHECK(inverted.pixel(matteX, 135)[0] == 0);
    CHECK(inverted.pixel(330, 135)[0] == 255);
    setMatte(model::TrackMatte::Luma, true); // keep: the white matte box shows too, the red only where it is bright
    CHECK(render::buildFramePlan(s.project(), 0, 480, 270).layers.size() == 2);
    const RgbaImage kept = frame();
    CHECK(kept.pixel(matteX, 135)[0] == 255);
    CHECK(kept.pixel(matteX, 135)[1] == 0); // red over white
    CHECK(kept.pixel(330, 135)[0] == 0);
    // No object on the track above at this frame: nothing shows.
    REQUIRE(s.editTimeline(QStringLiteral("move"), [&](model::Timeline& tl) {
        return model::edit::setClipEnabled(tl, matte, false);
    }));
    setMatte(model::TrackMatte::Alpha, false);
    CHECK(frame().pixel(330, 135)[0] == 0);

    // Saved and loaded.
    const std::string json = model::serializeProject(s.project(), {});
    CHECK(json.find("\"formatVersion\": 18") != std::string::npos);
    CHECK(json.find("\"trackMatte\": \"alpha\"") != std::string::npos);
    const auto loaded = model::parseProject(json, {});
    INFO(loaded.error);
    REQUIRE(loaded.data);
    CHECK(loaded.data->scenes[0].timeline.findClip(red)->trackMatte == model::TrackMatte::Alpha);
    std::string bad = json;
    bad.replace(bad.find("\"alpha\""), 7, "\"shiny\"");
    CHECK_FALSE(model::parseProject(bad, {}).data);
}

TEST_CASE("track matte in the properties", "[phase1-ui]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1300);
    panel.show();
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    QApplication::processEvents();
    auto* combo = panel.findChild<QComboBox*>(QStringLiteral("prop.trackMatte"));
    auto* keep = panel.findChild<QCheckBox*>(QStringLiteral("prop.matteKeep"));
    REQUIRE(combo);
    REQUIRE(keep);
    CHECK(combo->count() == 5);
    CHECK_FALSE(keep->isEnabled());
    combo->setCurrentIndex(3);
    CHECK(s.timeline().tracks[0].clips.front().trackMatte == model::TrackMatte::Luma);
    QApplication::processEvents();
    CHECK(keep->isEnabled());
    keep->setChecked(true);
    CHECK(s.timeline().tracks[0].clips.front().matteKeepSource);
    s.undo();
    s.undo();
    CHECK(s.timeline().tracks[0].clips.front().trackMatte == model::TrackMatte::None);
}

TEST_CASE("curve editor and file field", "[phase1-ui]")
{
    CurveWidget w;
    w.resize(260, 260);
    w.show();
    std::vector<std::pair<double, double>> last;
    int edits = 0;
    QObject::connect(&w, &CurveWidget::edited, [&](const auto& pts) {
        last = pts;
        ++edits;
    });
    // Click on empty space: a new point there.
    click(&w, w.toWidget(64, 160));
    REQUIRE(edits == 1);
    REQUIRE(last.size() == 3);
    CHECK(std::abs(last[1].first - 64) < 2);
    CHECK(std::abs(last[1].second - 160) < 2);
    // Drag it.
    const QPointF from = w.toWidget(last[1].first, last[1].second);
    const QPointF to = w.toWidget(100, 60);
    QMouseEvent press(QEvent::MouseButtonPress, from, w.mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&w, &press);
    QMouseEvent move(QEvent::MouseMove, to, w.mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&w, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, to, w.mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&w, &release);
    REQUIRE(edits == 2);
    CHECK(std::abs(last[1].first - 100) < 2);
    CHECK(std::abs(last[1].second - 60) < 2);
    // Right click removes it; the ends cannot be removed.
    click(&w, w.toWidget(last[1].first, last[1].second), Qt::RightButton);
    CHECK(edits == 3);
    CHECK(last.size() == 2);
    click(&w, w.toWidget(0, 0), Qt::RightButton);
    CHECK(edits == 3);

    // Generated editors: curve and file for the effects that use them.
    AppSession s;
    std::string curveText, fileText;
    ParamEditHooks hooks;
    hooks.setNumber = [](const std::string&, double) {};
    hooks.setText = [&](const std::string& key, const std::string& v) { (key == "file" ? fileText : curveText) = v; };
    QWidget host;
    const model::EffectInfo* tone = model::findEffectInfo(model::effect_type::kToneCurve);
    REQUIRE(tone);
    ParamEditor* curve = createParamEditor(s, *tone->param("master"), Uuid::generate(), Uuid::generate(),
                                           QStringLiteral("tc"), hooks, true, &host);
    auto* cw = curve->findChild<CurveWidget*>(QStringLiteral("tc"));
    REQUIRE(cw);
    model::Effect e = model::makeEffect(*tone);
    e.text["master"] = "0,0 128,64 255,255";
    curve->showValues(e);
    CHECK(cw->points().size() == 3);
    curve->findChild<QPushButton*>(QStringLiteral("tc.reset"))->click();
    CHECK(curveText == model::kIdentityCurve);
    const model::EffectInfo* lut = model::findEffectInfo(model::effect_type::kLut);
    ParamEditor* file = createParamEditor(s, *lut->param("file"), Uuid::generate(), Uuid::generate(),
                                          QStringLiteral("lut"), hooks, true, &host);
    auto* edit = file->findChild<QLineEdit*>(QStringLiteral("lut"));
    REQUIRE(edit);
    CHECK(file->findChild<QPushButton*>(QStringLiteral("lut.browse")));
    edit->setText(QStringLiteral("/tmp/a.cube"));
    emit edit->editingFinished();
    CHECK(fileText == "/tmp/a.cube");
}

TEST_CASE("visual check of phase 1", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    // A test picture: a warm subject (orange disc, white text) on a green screen.
    QImage src(480, 270, QImage::Format_ARGB32);
    {
        QPainter p(&src);
        p.fillRect(src.rect(), QColor(0, 177, 64));
        p.setRenderHint(QPainter::Antialiasing);
        QRadialGradient g(QPointF(240, 135), 110);
        g.setColorAt(0, QColor(255, 210, 140));
        g.setColorAt(1, QColor(190, 90, 40));
        p.setBrush(g);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(240, 135), 100, 100);
        p.setPen(Qt::white);
        QFont f;
        f.setPixelSize(40);
        f.setBold(true);
        p.setFont(f);
        p.drawText(src.rect(), Qt::AlignCenter, QStringLiteral("Destiny"));
    }
    const QImage rgba = src.convertToFormat(QImage::Format_RGBA8888);
    RgbaImage base(480, 270);
    for (int y = 0; y < 270; ++y) {
        std::memcpy(base.pixel(0, y), rgba.constScanLine(y), 480 * 4);
    }
    // Checkerboard behind, to see transparency.
    auto onChecker = [](const RgbaImage& img) {
        QImage canvas(img.width, img.height, QImage::Format_RGB32);
        QPainter p(&canvas);
        for (int y = 0; y < img.height; y += 16) {
            for (int x = 0; x < img.width; x += 16) {
                p.fillRect(x, y, 16, 16, ((x + y) / 16) % 2 ? QColor(90, 90, 96) : QColor(60, 60, 66));
            }
        }
        p.drawImage(0, 0, QImage(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888));
        return canvas;
    };
    auto apply = [&](const RgbaImage& img, std::vector<model::Effect> fx) {
        render::EffectedImage e;
        e.image = img;
        render::applyVideoEffects(e, fx, {});
        return e.image;
    };
    auto make = [](const char* type, std::initializer_list<std::pair<const char*, double>> v) {
        model::Effect e = model::makeEffect(*model::findEffectInfo(type));
        for (const auto& [k, x] : v) {
            e.params[k] = x;
        }
        return e;
    };
    namespace et = model::effect_type;
    const auto keyed = apply(base, {make(et::kChromaKey, {})});
    model::Effect sCurve = make(et::kToneCurve, {});
    sCurve.text["master"] = "0,0 64,40 192,220 255,255";
    sCurve.text["blue"] = "0,30 255,230";
    const auto lutFile = std::filesystem::temp_directory_path() / "destiny_visual_teal.cube";
    {
        std::ofstream f(lutFile);
        f << "LUT_3D_SIZE 2\n0 0.05 0.1\n0.9 0.2 0.1\n0.1 0.8 0.7\n1 0.95 0.6\n0 0.2 0.5\n0.8 0.3 0.7\n0.2 0.9 1\n1 1 1\n";
    }
    model::Effect lut = make(et::kLut, {});
    lut.text["file"] = lutFile.string();
    struct Cell {
        QString name;
        RgbaImage img;
    };
    std::vector<Cell> cells = {
        {QStringLiteral("元の絵"), base},
        {QStringLiteral("クロマキー"), keyed},
        {QStringLiteral("ルミナンスキー（暗い部分を透過）"), apply(base, {make(et::kLumaKey, {{"level", 140}, {"softness", 40}})})},
        {QStringLiteral("マスク（星形・ぼかし）"), apply(keyed, {make(et::kMask, {{"shape", 5}, {"width", 240}, {"height", 240}, {"feather", 10}})})},
        {QStringLiteral("ディスプレイスメントマップ（ノイズ）"), apply(keyed, {make(et::kDisplacement, {{"amountX", 25}, {"amountY", 25}, {"size", 60}})})},
        {QStringLiteral("トーンカーブ（S字・青を持ち上げ）"), apply(keyed, {sCurve})},
        {QStringLiteral("レベル補正（入力 40〜200、ガンマ 1.4）"), apply(keyed, {make(et::kLevels, {{"inBlack", 40}, {"inWhite", 200}, {"gamma", 1.4}})})},
        {QStringLiteral("LUT（.cube）"), apply(keyed, {lut})},
    };
    // Track matte: the keyed picture inside a circle-masked text box (alpha) of the track above.
    AppSession s;
    const auto matteId = flatBox(s, 0, 0xFFFFFFFF, 0, 360);
    REQUIRE(s.editTimeline(QStringLiteral("m"), [&](model::Timeline& tl) {
        model::Effect m = make(et::kMask, {{"shape", 1}, {"width", 900}, {"height", 600}, {"feather", 120}});
        return model::edit::addEffect(tl, matteId, m, 0);
    }));
    const auto red = flatBox(s, 1, 0xFFE04050, 0, 900);
    REQUIRE(s.editTimeline(QStringLiteral("m"), [&](model::Timeline& tl) {
        return model::edit::setTrackMatte(tl, red, model::TrackMatte::Alpha, false);
    }));
    FrameRenderer renderer;
    cells.push_back({QStringLiteral("トラックマット（上の楕円を型に）"),
                     renderer.render(render::buildFramePlan(s.project(), 0, 480, 270), {})});
    const int cols = 3;
    QImage sheet(cols * 480, static_cast<int>((cells.size() + cols - 1) / cols) * 300, QImage::Format_RGB32);
    sheet.fill(QColor(24, 24, 28));
    QPainter p(&sheet);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const int x = static_cast<int>(i % cols) * 480;
        const int y = static_cast<int>(i / cols) * 300;
        p.drawImage(x, y, onChecker(cells[i].img));
        p.setPen(Qt::white);
        p.drawText(QRect(x, y + 272, 480, 26), Qt::AlignCenter, cells[i].name);
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/phase1_effects.png")));
    std::filesystem::remove(lutFile);

    // The tone curve settings as they appear in the effects panel.
    QWidget host;
    auto* form = new QFormLayout(&host);
    ParamEditHooks hooks;
    hooks.setNumber = [](const std::string&, double) {};
    hooks.setText = [](const std::string&, const std::string&) {};
    const model::EffectInfo* tone = model::findEffectInfo(et::kToneCurve);
    for (const char* key : {"master", "red"}) {
        ParamEditor* ed = createParamEditor(s, *tone->param(key), Uuid::generate(), Uuid::generate(),
                                            QString::fromLatin1(key), hooks, true, &host);
        ed->showValues(sCurve);
        form->addRow(QString::fromStdString(tone->param(key)->label), ed);
    }
    const model::EffectInfo* lutInfo = model::findEffectInfo(et::kLut);
    form->addRow(QString::fromStdString(lutInfo->param("file")->label),
                 createParamEditor(s, *lutInfo->param("file"), Uuid::generate(), Uuid::generate(), QStringLiteral("f"),
                                   hooks, true, &host));
    host.resize(360, 620);
    host.show();
    QApplication::processEvents();
    REQUIRE(host.grab().save(out + QStringLiteral("/phase1_curve_ui.png")));
}
