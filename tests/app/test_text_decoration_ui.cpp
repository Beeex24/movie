// 文字の装飾 (標準文字 / 影付き文字 / 縁取り文字 / 縁のみ ...): model, drawing, saving, properties.

#include "AppSession.h"
#include "preview/LayerRasterizer.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelineController.h"

#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Effects.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;
using model::TextDecoration;
using Catch::Approx;

namespace {

/// Count of pixels with alpha above `min` and their colour sum.
struct Coverage {
    int opaque = 0;
    int white = 0; ///< near white (the letters' colour)
    int dark = 0;  ///< near black (outline / shadow colour)
};

Coverage cover(const RgbaImage& img)
{
    Coverage c;
    for (std::size_t i = 0; i < img.pixels.size(); i += 4) {
        if (img.pixels[i + 3] < 200) {
            continue;
        }
        ++c.opaque;
        const int sum = img.pixels[i] + img.pixels[i + 1] + img.pixels[i + 2];
        c.white += sum > 700 ? 1 : 0;
        c.dark += sum < 60 ? 1 : 0;
    }
    return c;
}

} // namespace

TEST_CASE("text decoration: presets resolve from the font size", "[text-decoration]")
{
    model::TextStyle s;
    s.fontSize = 100;
    s.outlineColor = 0xFF102030;
    s.shadowColor = 0x40FFFFFF;
    s.background = true;
    s.decoration = TextDecoration::Custom;
    CHECK(model::resolvedTextStyle(s) == s); // custom: as is

    s.decoration = TextDecoration::Plain;
    auto r = model::resolvedTextStyle(s);
    CHECK_FALSE(r.outline);
    CHECK_FALSE(r.shadow);
    CHECK(r.fill);
    CHECK(r.background); // not part of the decoration

    s.decoration = TextDecoration::Shadow;
    r = model::resolvedTextStyle(s);
    CHECK(r.shadow);
    CHECK_FALSE(r.outline);
    CHECK(r.shadowColor == 0xFF102030); // the 影・縁色
    CHECK(r.shadowOffsetX == Approx(6.0));
    CHECK(r.shadowBlur == 0.0);
    s.decoration = TextDecoration::ShadowLight;
    CHECK(model::resolvedTextStyle(s).shadowColor == 0x80102030);

    s.decoration = TextDecoration::Outline;
    r = model::resolvedTextStyle(s);
    CHECK(r.outline);
    CHECK(r.outlineWidth == Approx(7.0));
    CHECK(r.fill);
    s.decoration = TextDecoration::OutlineThin;
    CHECK(model::resolvedTextStyle(s).outlineWidth == Approx(3.5));
    s.decoration = TextDecoration::OutlineOnly;
    CHECK_FALSE(model::resolvedTextStyle(s).fill);
    s.decoration = TextDecoration::OutlineOnlyThin;
    r = model::resolvedTextStyle(s);
    CHECK_FALSE(r.fill);
    CHECK(r.outlineWidth == Approx(3.5));
    // Proportional: twice the size, twice the outline.
    s.fontSize = 200;
    CHECK(model::resolvedTextStyle(s).outlineWidth == Approx(7.0));
    s.fontSize = 2000; // still within the limits of a text style
    CHECK(model::resolvedTextStyle(s).outlineWidth <= 200.0);
}

TEST_CASE("text decoration: drawing", "[text-decoration]")
{
    model::TextStyle s;
    s.fontSize = 120;
    s.color = 0xFFFFFFFF;
    s.outlineColor = 0xFF000000;
    s.background = false;
    auto draw = [&](TextDecoration d) {
        s.decoration = d;
        return cover(rasterizeText("■A", model::resolvedTextStyle(s), 1.0, 1.0));
    };
    const Coverage plain = draw(TextDecoration::Plain);
    CHECK(plain.white > 1000);
    CHECK(plain.dark == 0);
    const Coverage outline = draw(TextDecoration::Outline);
    CHECK(outline.dark > 300);
    CHECK(outline.white > plain.white / 2);
    const Coverage thin = draw(TextDecoration::OutlineThin);
    CHECK(thin.dark < outline.dark);
    CHECK(thin.dark > 0);
    // 縁のみ: no white letters, only the dark outline.
    const Coverage only = draw(TextDecoration::OutlineOnly);
    CHECK(only.white == 0);
    CHECK(only.dark > 300);
    // 影付き文字: the letters plus a dark copy beside them; (薄) is half transparent.
    const Coverage shadow = draw(TextDecoration::Shadow);
    CHECK(shadow.white == Approx(plain.white).epsilon(0.05));
    CHECK(shadow.dark > 100);
    const Coverage light = draw(TextDecoration::ShadowLight);
    CHECK(light.dark == 0); // half transparent: not counted as opaque
    CHECK(light.white == Approx(plain.white).epsilon(0.05));
}

TEST_CASE("text decoration: saving and properties", "[text-decoration]")
{
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(420, 1300);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0));
    QApplication::processEvents();
    auto* deco = panel.findChild<QComboBox*>(QStringLiteral("prop.decoration"));
    auto* width = panel.findChild<QDoubleSpinBox*>(QStringLiteral("prop.outlineWidth"));
    auto* fill = panel.findChild<QCheckBox*>(QStringLiteral("prop.fill"));
    REQUIRE(deco);
    REQUIRE(width);
    REQUIRE(fill);
    QStringList names;
    for (int i = 0; i < deco->count(); ++i) {
        names << deco->itemText(i);
    }
    CHECK(names.mid(0, 7) == QStringList{QStringLiteral("標準文字"), QStringLiteral("影付き文字"),
                                         QStringLiteral("影付き文字(薄)"), QStringLiteral("縁取り文字"),
                                         QStringLiteral("縁取り文字(細)"), QStringLiteral("縁のみ"),
                                         QStringLiteral("縁のみ(細)")});
    // Existing / new texts keep their own values (カスタム).
    CHECK(deco->currentData().toInt() == static_cast<int>(TextDecoration::Custom));
    CHECK(width->isEnabled());

    deco->setCurrentIndex(deco->findData(static_cast<int>(TextDecoration::OutlineOnly)));
    const auto& clip = s.timeline().tracks[0].clips.front();
    CHECK(clip.textStyle.decoration == TextDecoration::OutlineOnly);
    QApplication::processEvents();
    CHECK_FALSE(width->isEnabled()); // derived from the size
    CHECK(width->value() == Approx(clip.textStyle.fontSize * model::kDecorationOutline).margin(0.05));
    CHECK_FALSE(fill->isChecked());

    // Saved and loaded.
    const std::string json = model::serializeProject(s.project(), {});
    CHECK(json.find("\"formatVersion\": 17") != std::string::npos);
    CHECK(json.find("\"decoration\": \"outlineOnly\"") != std::string::npos);
    const auto loaded = model::parseProject(json, {});
    INFO(loaded.error);
    REQUIRE(loaded.data);
    CHECK(loaded.data->scenes[0].timeline.tracks[0].clips.front().textStyle.decoration == TextDecoration::OutlineOnly);
    std::string bad = json;
    bad.replace(bad.find("\"outlineOnly\""), 13, "\"sparkly\"");
    CHECK_FALSE(model::parseProject(bad, {}).data);

    // To カスタム: the same look, now editable.
    deco->setCurrentIndex(deco->findData(static_cast<int>(TextDecoration::Custom)));
    const auto& now = s.timeline().tracks[0].clips.front().textStyle;
    CHECK(now.decoration == TextDecoration::Custom);
    CHECK_FALSE(now.fill);
    CHECK(now.outline);
    CHECK(now.outlineWidth == Approx(now.fontSize * model::kDecorationOutline));
    QApplication::processEvents();
    CHECK(width->isEnabled());
    s.undo();
    s.undo();
    CHECK(s.timeline().tracks[0].clips.front().textStyle.decoration == TextDecoration::Custom);
    CHECK(s.timeline().tracks[0].clips.front().textStyle.fill);
}

TEST_CASE("visual check of text decorations", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    const QStringList names{QStringLiteral("標準文字"),       QStringLiteral("影付き文字"),
                            QStringLiteral("影付き文字(薄)"), QStringLiteral("縁取り文字"),
                            QStringLiteral("縁取り文字(細)"), QStringLiteral("縁のみ"),
                            QStringLiteral("縁のみ(細)")};
    QImage sheet(900, 7 * 110, QImage::Format_RGB32);
    QPainter p(&sheet);
    QLinearGradient g(0, 0, 900, 0);
    g.setColorAt(0, QColor(40, 90, 160));
    g.setColorAt(1, QColor(230, 170, 60));
    p.fillRect(sheet.rect(), g);
    model::TextStyle s;
    s.fontSize = 72;
    s.color = 0xFFFFFFFF;
    s.outlineColor = 0xFF101018;
    for (int i = 0; i < 7; ++i) {
        s.decoration = static_cast<TextDecoration>(i + 1);
        const RgbaImage img = rasterizeText("てえすと Destiny", model::resolvedTextStyle(s), 1.0, 1.0);
        const QImage q(img.pixels.data(), img.width, img.height, img.width * 4, QImage::Format_RGBA8888);
        p.drawImage(220, i * 110 + 55 - img.height / 2, q);
        p.setPen(Qt::white);
        QFont f = p.font();
        f.setPixelSize(20);
        p.setFont(f);
        p.drawText(QRect(10, i * 110, 200, 110), Qt::AlignVCenter, names[i]);
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/text_decorations.png")));

    AppSession sess;
    PropertiesPanel panel(sess);
    panel.resize(420, 1300);
    panel.show();
    REQUIRE(sess.timelineController().addTextClip(sess.timeline().tracks[0].id, 0));
    QApplication::processEvents();
    auto* deco = panel.findChild<QComboBox*>(QStringLiteral("prop.decoration"));
    deco->setCurrentIndex(deco->findData(static_cast<int>(TextDecoration::Shadow)));
    QApplication::processEvents();
    REQUIRE(panel.grab().save(out + QStringLiteral("/text_decoration_properties.png")));
}

TEST_CASE("visual check of the flip effect", "[.][visual]")
{
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (out.isEmpty()) {
        SKIP("DESTINY_VISUAL_DIR not set");
    }
    model::TextStyle s;
    s.fontSize = 90;
    s.color = 0xFFFF8040;
    s.outlineColor = 0xFF102040;
    s.decoration = TextDecoration::Outline;
    const RgbaImage base = rasterizeText("反転 Flip →", model::resolvedTextStyle(s), 1.0, 1.0);
    const model::EffectInfo* info = model::findEffectInfo(model::effect_type::kFlip);
    REQUIRE(info);
    const std::vector<std::pair<QString, std::vector<std::pair<const char*, double>>>> rows = {
        {QStringLiteral("元の絵"), {{"horizontal", 0}}},
        {QStringLiteral("左右反転"), {{"horizontal", 1}}},
        {QStringLiteral("上下反転"), {{"horizontal", 0}, {"vertical", 1}}},
        {QStringLiteral("輝度反転"), {{"horizontal", 0}, {"luminance", 1}}},
        {QStringLiteral("色相反転"), {{"horizontal", 0}, {"hue", 1}}},
        {QStringLiteral("透明度反転"), {{"horizontal", 0}, {"alpha", 1}}},
    };
    QImage sheet(260 + base.width, static_cast<int>(rows.size()) * (base.height + 16), QImage::Format_RGB32);
    QPainter p(&sheet);
    QLinearGradient g(0, 0, sheet.width(), 0);
    g.setColorAt(0, QColor(40, 90, 160));
    g.setColorAt(1, QColor(90, 160, 110));
    p.fillRect(sheet.rect(), g);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        model::Effect e = model::makeEffect(*info);
        for (const auto& [k, v] : rows[i].second) {
            e.params[k] = v;
        }
        render::EffectedImage img;
        img.image = base;
        render::applyVideoEffects(img, {e}, {});
        const QImage q(img.image.pixels.data(), img.image.width, img.image.height, img.image.width * 4,
                       QImage::Format_RGBA8888);
        const int y = static_cast<int>(i) * (base.height + 16);
        p.drawImage(240, y + 8, q);
        p.setPen(Qt::white);
        QFont f = p.font();
        f.setPixelSize(22);
        p.setFont(f);
        p.drawText(QRect(12, y, 220, base.height + 16), Qt::AlignVCenter, rows[i].first);
    }
    p.end();
    REQUIRE(sheet.save(out + QStringLiteral("/flip_effect.png")));
}
