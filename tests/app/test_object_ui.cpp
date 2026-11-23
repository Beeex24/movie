#include "../media/TestMedia.h"

#include "AppSession.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/LayerRasterizer.h"
#include "preview/PreviewInteraction.h"
#include "preview/PreviewPresenter.h"
#include "preview/PreviewView.h"
#include "properties/PropertiesPanel.h"
#include "properties/PropertyWidgets.h"
#include "timeline/TimelineController.h"

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QWidget>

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

int opaquePixels(const RgbaImage& img)
{
    int n = 0;
    for (std::size_t i = 3; i < img.pixels.size(); i += 4) {
        n += img.pixels[i] > 200 ? 1 : 0;
    }
    return n;
}

const model::Clip& firstClip(AppSession& s, std::size_t track = 0)
{
    return s.timeline().tracks[track].clips.front();
}

} // namespace

TEST_CASE("styled text rasterization", "[object-ui]")
{
    model::TextStyle s;
    s.outline = false;
    const RgbaImage small = rasterizeText("Destiny", s, 1.0, 1.0);
    const RgbaImage big = rasterizeText("Destiny", s, 2.0, 2.0);
    CHECK(big.width > small.width * 3 / 2);
    CHECK(big.height > small.height * 3 / 2);
    CHECK(opaquePixels(small) > 100);

    // Outline grows the image and adds outline-coloured pixels.
    s.outline = true;
    s.outlineColor = 0xFFFF0000;
    s.outlineWidth = 8;
    const RgbaImage outlined = rasterizeText("Destiny", s, 1.0, 1.0);
    CHECK(outlined.width >= small.width + 16);
    bool red = false;
    for (std::size_t i = 0; i < outlined.pixels.size(); i += 4) {
        red = red || (outlined.pixels[i] > 200 && outlined.pixels[i + 1] < 50 && outlined.pixels[i + 3] > 200);
    }
    CHECK(red);

    // Background fills the block: the centre is opaque even between letters.
    s.background = true;
    s.backgroundColor = 0xFF102030;
    const RgbaImage boxed = rasterizeText("I I", s, 1.0, 1.0);
    CHECK(boxed.pixel(boxed.width / 2, boxed.height / 2)[3] == 255);

    // A shadow offset to the right keeps the image centred on the text.
    s.background = false;
    s.shadow = true;
    s.shadowOffsetX = 40;
    s.shadowOffsetY = 0;
    s.shadowBlur = 0;
    const RgbaImage shadowed = rasterizeText("Destiny", s, 1.0, 1.0);
    CHECK(shadowed.width >= outlined.width + 70);

    // Empty text is a 1x1 transparent image, not a crash.
    const RgbaImage empty = rasterizeText("", s, 1.0, 1.0);
    CHECK(empty.width == 1);

    RgbaImage dot(21, 21, 255, 255, 255, 0);
    dot.pixel(10, 10)[3] = 255;
    blurAlpha(dot, 2);
    CHECK(dot.pixel(10, 10)[3] < 255);
    CHECK(dot.pixel(12, 10)[3] > 0);
}

TEST_CASE("preview: drag to move, corner to scale, knob to rotate", "[object-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession s;
    PreviewPresenter presenter(s);
    presenter.setScaleDivisor(4); // canvas 480x270
    QWidget host;
    PreviewView* view = createPreviewView(&host);
    view->setCanvasSize(presenter.canvasSize());
    view->widget()->resize(496, 286); // 8px margins -> exactly 1 widget px per canvas px
    host.resize(496, 286);
    host.show();
    PreviewInteraction interaction(s, presenter, *view);
    auto& tc = s.timelineController();

    const auto image = importReady(s, "image.png"); // 640x360 -> fills the 16:9 frame
    REQUIRE(tc.placeAssets({image}, s.timeline().tracks[0].id, 0));
    // Make it half size so that corners are inside the canvas.
    model::Transform half;
    half.scaleX = half.scaleY = 0.5;
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        return model::edit::setTransform(tl, tl.tracks[0].clips[0].id, half);
    }));
    tc.setPlayhead(10);
    REQUIRE(waitUntil([&] { return presenter.currentFrame() == 10 && presenter.currentBoxes().size() == 1; }));
    const auto box = presenter.currentBoxes().front();
    CHECK(box.width == 240.0);
    CHECK(box.height == 135.0);

    const QTransform map = canvasToWidget(view->widget()->size(), view->canvasSize());
    const QPointF center = map.map(QPointF(box.centerX, box.centerY));
    const auto steps = s.history().size();

    // Click on empty canvas clears the selection.
    interaction.press(map.map(QPointF(5, 5)), Qt::NoModifier);
    interaction.release();
    CHECK(tc.selection().empty());

    // Move: 30 widget px = 30 canvas px = 120 project px (1/4 preview).
    REQUIRE(interaction.press(center, Qt::NoModifier));
    CHECK(tc.isSelected(firstClip(s).id));
    interaction.move(center + QPointF(15, 5), Qt::NoModifier);
    interaction.move(center + QPointF(30, 10), Qt::NoModifier);
    interaction.release();
    CHECK(firstClip(s).transform.x == 120.0);
    CHECK(firstClip(s).transform.y == 40.0);
    CHECK(s.history().size() == steps + 1); // whole drag = one undo step

    // Shift constrains the move to one axis.
    REQUIRE(waitUntil([&] { return presenter.currentBoxes().front().centerX == box.centerX + 30; }));
    const QPointF c2 = map.map(QPointF(presenter.currentBoxes().front().centerX, presenter.currentBoxes().front().centerY));
    interaction.press(c2, Qt::NoModifier);
    interaction.move(c2 + QPointF(20, 3), Qt::ShiftModifier);
    interaction.release();
    CHECK(firstClip(s).transform.y == 40.0);
    CHECK(firstClip(s).transform.x == 200.0);

    // Corner: dragging the bottom-right corner outward doubles the size.
    REQUIRE(waitUntil([&] { return presenter.currentBoxes().front().centerX == box.centerX + 50; }));
    const auto b2 = presenter.currentBoxes().front();
    const QPointF corner = map.map(QPointF(b2.centerX + b2.width / 2, b2.centerY + b2.height / 2));
    CHECK(interaction.hitTest(corner) == PreviewInteraction::Hit::Corner);
    interaction.press(corner, Qt::NoModifier);
    interaction.move(corner + QPointF(b2.width / 2, b2.height / 2), Qt::NoModifier);
    interaction.release();
    CHECK(std::abs(firstClip(s).transform.scaleX - 1.0) < 0.01);
    CHECK(std::abs(firstClip(s).transform.scaleY - 1.0) < 0.01);

    // Rotate: the knob above the box, dragged a quarter turn around the centre.
    model::Transform small = firstClip(s).transform;
    small.scaleX = small.scaleY = 0.3;
    small.x = small.y = 0;
    REQUIRE(s.editTimeline(QStringLiteral("t"), [&](model::Timeline& tl) {
        return model::edit::setTransform(tl, tl.tracks[0].clips[0].id, small);
    }));
    REQUIRE(waitUntil([&] { return std::abs(presenter.currentBoxes().front().width - 144.0) < 1; }));
    const auto b3 = presenter.currentBoxes().front();
    const QPointF knob = map.map(QPointF(b3.centerX, b3.centerY - b3.height / 2 - 28));
    REQUIRE(interaction.hitTest(knob) == PreviewInteraction::Hit::Rotate);
    const QPointF ctr = map.map(QPointF(b3.centerX, b3.centerY));
    interaction.press(knob, Qt::NoModifier);
    interaction.move(ctr + QPointF(80, 0), Qt::ShiftModifier); // to the right of the centre = +90°
    interaction.release();
    CHECK(firstClip(s).transform.rotation == 90.0);

    // Undo the rotation in one step.
    s.undo();
    CHECK(firstClip(s).transform.rotation == 0.0);
}

TEST_CASE("properties panel edits the selected object", "[object-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession s;
    PropertiesPanel panel(s);
    panel.resize(360, 900);
    panel.show();
    auto& tc = s.timelineController();
    CHECK_FALSE(panel.shownClip());

    const auto video = importReady(s, "video_ntsc.mp4"); // 320x240 with audio
    REQUIRE(tc.placeAssets({video}, s.timeline().tracks[0].id, 30));
    // Selecting the video selects its audio too; the panel shows the video.
    REQUIRE(panel.shownClip() == firstClip(s).id);

    auto spin = [&](const char* name) {
        auto* w = panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
        REQUIRE(w);
        return w;
    };
    const auto steps = s.history().size();
    spin("prop.x")->setValue(-150);
    spin("prop.x")->setValue(-160); // same field again: merged into one step
    CHECK(firstClip(s).transform.x == -160.0);
    CHECK(s.history().size() == steps + 1);

    spin("prop.scaleX")->setValue(50); // keep aspect: Y follows
    CHECK(firstClip(s).transform.scaleX == 0.5);
    CHECK(firstClip(s).transform.scaleY == 0.5);
    // Width in pixels: base 1440x1080 (4:3 fitted into 1920x1080) x 0.5 = 720.
    CHECK(spin("prop.width")->value() == 720.0);
    spin("prop.width")->setValue(1440);
    CHECK(std::abs(firstClip(s).transform.scaleX - 1.0) < 1e-9);
    CHECK(std::abs(firstClip(s).transform.scaleY - 1.0) < 1e-9);

    spin("prop.rotation")->setValue(-12.5);
    spin("prop.opacity")->setValue(40);
    CHECK(firstClip(s).transform.rotation == -12.5);
    CHECK(std::abs(firstClip(s).transform.opacity - 0.4) < 1e-9);

    // Fades are entered in seconds and stored in frames (30 fps project).
    spin("prop.fadeIn")->setValue(0.5);
    CHECK(firstClip(s).fade.inFrames == 15);
    spin("prop.fadeOut")->setValue(10); // longer than the clip: refused, value restored
    CHECK(firstClip(s).fade.outFrames == 0);
    CHECK(spin("prop.fadeOut")->value() == 0.0);

    // Audio of the linked clip.
    auto* useAudio = panel.findChild<QCheckBox*>(QStringLiteral("prop.audioEnabled"));
    REQUIRE(useAudio);
    useAudio->setChecked(false);
    CHECK_FALSE(s.timeline().tracks[2].clips[0].enabled);
    spin("prop.volume")->setValue(150);
    CHECK(s.timeline().tracks[2].clips[0].volume == 1.5);

    // Timing: start frame moves the clip together with its audio.
    auto* start = panel.findChild<QSpinBox*>(QStringLiteral("prop.start"));
    REQUIRE(start);
    start->setValue(45);
    CHECK(firstClip(s).start == 45);
    CHECK(s.timeline().tracks[2].clips[0].start == 45);

    // Text objects get the text section.
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    REQUIRE(panel.shownClip() == firstClip(s, 1).id);
    auto* text = panel.findChild<QPlainTextEdit*>(QStringLiteral("prop.text"));
    REQUIRE(text);
    CHECK(text->isVisibleTo(&panel));
    text->setPlainText(QStringLiteral("こんにちは\n世界"));
    REQUIRE(waitUntil([&] { return firstClip(s, 1).text == "こんにちは\n世界"; }, 3000));
    spin("prop.fontSize")->setValue(120);
    CHECK(firstClip(s, 1).textStyle.fontSize == 120.0);
    auto* color = panel.findChild<ColorButton*>(QStringLiteral("prop.color"));
    REQUIRE(color);
    emit color->colorChanged(0xFF00FF00);
    CHECK(firstClip(s, 1).textStyle.color == 0xFF00FF00);
    auto* shadow = panel.findChild<QCheckBox*>(QStringLiteral("prop.shadow"));
    shadow->setChecked(true);
    CHECK(firstClip(s, 1).textStyle.shadow);
    CHECK_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("prop.width"))->isVisibleTo(&panel));

    // Undo brings the panel back in sync.
    s.undo();
    CHECK_FALSE(firstClip(s, 1).textStyle.shadow);
    CHECK_FALSE(shadow->isChecked());

    // Locked track: the sections are read-only.
    REQUIRE(tc.setTrackLocked(s.timeline().tracks[1].id, true));
    tc.select({firstClip(s, 1).id});
    CHECK_FALSE(spin("prop.fontSize")->isEnabled());

    // Several unrelated clips: no editor.
    tc.select({firstClip(s, 0).id, firstClip(s, 1).id});
    CHECK_FALSE(panel.shownClip());
}
