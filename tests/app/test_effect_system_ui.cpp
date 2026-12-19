#include "AppSession.h"
#include "effects/EffectBrowser.h"
#include "effects/EffectCard.h"
#include "effects/EffectsPanel.h"
#include "keyframes/KeyframeButton.h"
#include "properties/PropertyWidgets.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/render/EffectDefinition.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QSlider>
#include <QToolButton>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <random>

using namespace destiny;
using namespace destiny::ui;

namespace {

template <typename T>
T* child(QWidget& w, const QString& name)
{
    QApplication::processEvents(); // queued menu actions, deferred deletion of rebuilt cards
    auto* found = w.findChild<T*>(name);
    INFO(name.toStdString());
    REQUIRE(found);
    return found;
}

const std::vector<model::Effect>& effectsOf(AppSession& s)
{
    return s.timeline().tracks[0].clips.at(0).effects;
}

/// A visual effect using every parameter type (no-op processing).
void registerAllTypesEffect()
{
    static const bool done = [] {
        model::EffectInfo i;
        i.type = "uitest.alltypes";
        i.name = "全種類テスト";
        i.description = "UI テスト用";
        i.category = model::EffectCategory::Special;
        auto num = [](const char* key, model::EffectParamType t, double min, double max, double def) {
            model::EffectParamInfo p;
            p.key = key;
            p.label = key;
            p.type = t;
            p.min = min;
            p.max = max;
            p.defaultValue = def;
            return p;
        };
        auto amount = num("amount", model::EffectParamType::Number, 0, 100, 50);
        auto count = num("count", model::EffectParamType::Integer, 1, 10, 3);
        count.ui = model::ParamUi::SpinBox;
        auto flag = num("flag", model::EffectParamType::Bool, 0, 1, 0);
        auto mode = num("mode", model::EffectParamType::Choice, 0, 1, 0);
        mode.choices = {"A", "B", "C"};
        auto tint = num("tint", model::EffectParamType::Color, 0, 1, 0);
        tint.defaultValue = 0xFF0000FF;
        auto center = num("center", model::EffectParamType::Point, -500, 500, 0);
        auto caption = num("caption", model::EffectParamType::Text, 0, 1, 0);
        caption.defaultText = "abc";
        i.params = {amount, count, flag, mode, tint, center, caption};
        const std::string err = render::registerEffect(
            {i, render::makeProcessor([](render::EffectedImage&, const model::Effect&, const render::EffectContext&) {}),
             std::nullopt, nullptr});
        INFO(err);
        REQUIRE(err.empty());
        return true;
    }();
    (void)done;
}

void dropOn(QWidget* area, const model::EffectId& id, QPoint at)
{
    QMimeData mime;
    mime.setData(QString::fromLatin1(kEffectDragMime), QByteArray::fromStdString(id.toString()));
    QDragEnterEvent enter(at, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(area, &enter);
    REQUIRE(enter.isAccepted());
    QDragMoveEvent move(at, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(area, &move);
    QDropEvent drop(QPointF(at), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(area, &drop);
    QApplication::processEvents();
}

struct TempFolder {
    std::filesystem::path path;
    TempFolder()
    {
        std::mt19937_64 rng(std::random_device{}());
        path = std::filesystem::temp_directory_path() / ("destiny_ui_presets_" + std::to_string(rng()));
    }
    ~TempFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

} // namespace

TEST_CASE("effect browser: categories, search, descriptions, target filter", "[effects-ui][effect-system]")
{
    EffectBrowser browser(model::ClipKind::Text);
    CHECK(browser.visibleCount() >= 7); // all visual effects
    browser.setQuery(QStringLiteral("ぼかし"));
    // ぼかし itself, then the rest of the category "ブラー・ぼかし" (シャープ etc.).
    CHECK(browser.visibleCount() == static_cast<int>(model::effectRegistry().search("ぼかし").size()));
    CHECK(browser.visibleCount() >= 2);
    CHECK(browser.selectedType() == "destiny.blur"); // name matches first
    CHECK(browser.findChild<QLabel*>(QStringLiteral("fxbrowser.description"))->text().contains(QStringLiteral("ぼかし")));
    browser.setQuery(QStringLiteral("volume"));
    CHECK(browser.visibleCount() == 0); // audio effect, not for text objects
    CHECK(browser.selectedType().empty());
    CHECK_FALSE(browser.findChild<QWidget*>(QStringLiteral("fxbrowser.add"))->isEnabled());
    browser.setQuery({});
    CHECK(browser.select("destiny.rotate"));
    CHECK(browser.selectedType() == "destiny.rotate");

    EffectBrowser audio(model::ClipKind::Audio);
    CHECK(audio.visibleCount() == 1);
    CHECK(audio.selectedType() == "destiny.volume");
}

TEST_CASE("effect cards: duplicate, collapse, rename, reset, drag & drop with undo", "[effects-ui][effect-system]")
{
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(400, 1200);
    panel.show();
    auto& tc = s.timelineController();
    REQUIRE(tc.addTextClip(s.timeline().tracks[0].id, 0));
    EffectStackView& stack = *panel.visualStack();

    // The add menu has a search entry and category sub-menus with descriptions.
    auto* add = child<QToolButton>(panel, QStringLiteral("fx.add"));
    REQUIRE(add->menu()->findChild<QAction*>(QStringLiteral("fx.add.browse")));
    QAction* blurEntry = add->menu()->findChild<QAction*>(QStringLiteral("fx.add.destiny.blur"));
    REQUIRE(blurEntry);
    CHECK_FALSE(blurEntry->toolTip().isEmpty());
    CHECK(qobject_cast<QMenu*>(blurEntry->parent())->title() == QStringLiteral("ブラー・ぼかし"));

    const auto steps = s.history().size();
    blurEntry->trigger();
    REQUIRE(stack.addEffect("destiny.color"));
    REQUIRE(effectsOf(s).size() == 2);
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.radius"))->setValue(12);

    // Duplicate: the copy follows the original, with its values.
    child<QToolButton>(panel, QStringLiteral("fx.0.duplicate"))->click();
    REQUIRE(effectsOf(s).size() == 3);
    CHECK(effectsOf(s)[1].type == "destiny.blur");
    CHECK(effectsOf(s)[1].value("radius") == 12.0);
    CHECK(effectsOf(s)[1].id != effectsOf(s)[0].id);
    CHECK(child<QLabel>(panel, QStringLiteral("fx.2.badge"))->text() == QStringLiteral("3"));
    CHECK(s.history().size() == steps + 4);

    // Collapse is kept when the cards are rebuilt (view state only).
    child<QToolButton>(panel, QStringLiteral("fx.1.collapse"))->click();
    CHECK(stack.cards()[1]->collapsed());
    CHECK_FALSE(child<QDoubleSpinBox>(panel, QStringLiteral("fx.1.radius"))->isVisibleTo(stack.cards()[1]));
    REQUIRE(stack.addEffect("destiny.sharpen"));
    child<QLabel>(panel, QStringLiteral("fx.3.badge")); // rebuilt
    CHECK(stack.cards()[1]->collapsed());
    CHECK_FALSE(stack.cards()[0]->collapsed());
    CHECK(s.history().size() == steps + 5); // collapsing is not an edit

    // Rename; empty name = the effect's own name again.
    REQUIRE(stack.renameEffect(0, "背景ぼかし"));
    CHECK(child<QLabel>(panel, QStringLiteral("fx.0.name"))->text() == QStringLiteral("背景ぼかし"));
    REQUIRE(stack.renameEffect(0, ""));
    CHECK(child<QLabel>(panel, QStringLiteral("fx.0.name"))->text() == QStringLiteral("ぼかし"));

    // Reset from the card menu.
    EffectCard* first = stack.cards()[0];
    first->populateMenu();
    QAction* reset = first->menu()->findChild<QAction*>(QStringLiteral("fx.0.reset"));
    REQUIRE(reset);
    reset->trigger();
    QApplication::processEvents(); // queued
    CHECK(effectsOf(s)[0].value("radius") == 10.0); // the default
    s.undo();
    CHECK(effectsOf(s)[0].value("radius") == 12.0);
    REQUIRE(s.history().canRedo()); // the undone reset stays redoable until the next edit

    // Drag & drop: move the sharpen card (last) to the top.
    CHECK(indexForDropSlot(3, 0) == 0);
    CHECK(indexForDropSlot(0, 4) == 3);
    CHECK(indexForDropSlot(1, 2) == 1); // just below itself: no move
    const model::EffectId sharpen = effectsOf(s)[3].id;
    const auto before = s.history().size() - 1; // the next edit replaces the redoable reset
    auto* area = child<QWidget>(panel, QStringLiteral("fx.cards"));
    dropOn(area, sharpen, QPoint(20, 2));
    REQUIRE(effectsOf(s)[0].id == sharpen);
    CHECK(s.history().size() == before + 1);
    CHECK(child<QLabel>(panel, QStringLiteral("fx.0.name"))->text() == QStringLiteral("シャープ"));
    // Dropping a card at its own place changes nothing.
    dropOn(area, sharpen, QPoint(20, 2));
    CHECK(s.history().size() == before + 1);
    s.undo();
    CHECK(effectsOf(s)[3].id == sharpen);
    s.redo();
    CHECK(effectsOf(s)[0].id == sharpen);

    // Drags of effects from another object are refused.
    QMimeData foreign;
    foreign.setData(QString::fromLatin1(kEffectDragMime), QByteArray::fromStdString(Uuid::generate().toString()));
    QDragEnterEvent enter(QPoint(5, 5), Qt::MoveAction, &foreign, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(area, &enter);
    CHECK_FALSE(enter.isAccepted());

    // Locked track: no editing controls.
    REQUIRE(tc.setTrackLocked(s.timeline().tracks[0].id, true));
    CHECK_FALSE(child<QToolButton>(panel, QStringLiteral("fx.0.duplicate"))->isEnabled());
    CHECK_FALSE(child<QWidget>(panel, QStringLiteral("fx.0.grip"))->isEnabled());
    CHECK_FALSE(stack.dropEffect(sharpen, 4));
    CHECK_FALSE(stack.renameEffect(0, "x"));
}

TEST_CASE("parameter widgets are generated for every type and edit with undo", "[effects-ui][effect-system]")
{
    registerAllTypesEffect();
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(400, 1200);
    panel.show();
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    EffectStackView& stack = *panel.visualStack();
    REQUIRE(stack.addEffect("uitest.alltypes"));
    const auto& e = [&]() -> const model::Effect& { return effectsOf(s)[0]; };
    const auto steps = s.history().size();

    // Number with slider: the slider drives the box; dragging is one undo step.
    auto* slider = child<QSlider>(panel, QStringLiteral("fx.0.amount.slider"));
    auto* amount = child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.amount"));
    CHECK(amount->value() == 50.0);
    slider->setValue(slider->maximum() / 4);
    slider->setValue(slider->maximum() / 5);
    CHECK(e().value("amount") == 20.0);
    CHECK(s.history().size() == steps + 1);
    CHECK(child<KeyframeButton>(panel, QStringLiteral("fx.0.amount.key")));

    // Integer as a spin box only.
    CHECK_FALSE(panel.findChild<QSlider*>(QStringLiteral("fx.0.count.slider")));
    auto* count = child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.count"));
    CHECK(count->decimals() == 0);
    count->setValue(7);
    CHECK(e().value("count") == 7.0);

    child<QCheckBox>(panel, QStringLiteral("fx.0.flag"))->setChecked(true);
    CHECK(e().value("flag") == 1.0);
    auto* mode = child<QComboBox>(panel, QStringLiteral("fx.0.mode"));
    CHECK(mode->count() == 3);
    CHECK_FALSE(panel.findChild<KeyframeButton*>(QStringLiteral("fx.0.mode.key"))); // choices are not animated
    mode->setCurrentIndex(2);
    CHECK(e().value("mode") == 2.0);

    auto* tint = child<ColorButton>(panel, QStringLiteral("fx.0.tint"));
    CHECK(tint->color() == 0xFFFF0000u); // 0xRRGGBBAA FF0000FF shown as ARGB
    emit tint->colorChanged(0x8000FF00u);
    CHECK(static_cast<std::uint32_t>(e().value("tint")) == 0x00FF0080u);

    // Point: X and Y, each keyframeable.
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.center.x"))->setValue(120);
    child<QDoubleSpinBox>(panel, QStringLiteral("fx.0.center.y"))->setValue(-40);
    CHECK(e().value("center.x") == 120.0);
    CHECK(e().value("center.y") == -40.0);
    auto* ykey = child<KeyframeButton>(panel, QStringLiteral("fx.0.center.y.key"));
    ykey->toggle();
    CHECK(e().animations.count("center.y") == 1);

    auto* caption = child<QLineEdit>(panel, QStringLiteral("fx.0.caption"));
    CHECK(caption->text() == QStringLiteral("abc"));
    caption->setText(QStringLiteral("テロップ"));
    emit caption->editingFinished();
    CHECK(e().textValue("caption") == "テロップ");
    const auto afterEdits = s.history().size();

    // Presets: save, change, apply from the card menu (one undo step).
    TempFolder folder;
    stack.setPresetFolder(folder.path);
    CHECK_FALSE(stack.savePreset(0, "   ").isEmpty());
    REQUIRE(stack.savePreset(0, "強め").isEmpty());
    CHECK(stack.presetNames("uitest.alltypes") == std::vector<std::string>{"強め"});
    CHECK(s.history().size() == afterEdits); // saving a preset is not an edit
    REQUIRE(stack.renameEffect(0, "保持される名前"));
    EffectCard* card = stack.cards()[0];
    card->populateMenu();
    REQUIRE(card->menu()->findChild<QAction*>(QStringLiteral("fx.0.reset")));
    card->menu()->findChild<QAction*>(QStringLiteral("fx.0.reset"))->trigger();
    QApplication::processEvents();
    CHECK(e().textValue("caption") == "abc");
    CHECK(e().value("mode") == 0.0);
    CHECK(e().animations.empty());
    card = stack.cards()[0];
    card->populateMenu();
    QAction* apply = card->menu()->findChild<QAction*>(QStringLiteral("fx.0.preset.強め"));
    REQUIRE(apply);
    const auto beforeApply = s.history().size();
    apply->trigger();
    QApplication::processEvents();
    CHECK(s.history().size() == beforeApply + 1);
    CHECK(e().textValue("caption") == "テロップ");
    CHECK(e().value("mode") == 2.0);
    CHECK(e().value("center.x") == 120.0);
    CHECK(e().name == "保持される名前");
    CHECK(child<QComboBox>(panel, QStringLiteral("fx.0.mode"))->currentIndex() == 2); // widgets follow
    CHECK(child<QLineEdit>(panel, QStringLiteral("fx.0.caption"))->text() == QStringLiteral("テロップ"));
    s.undo();
    CHECK(e().textValue("caption") == "abc");
    CHECK(child<QLineEdit>(panel, QStringLiteral("fx.0.caption"))->text() == QStringLiteral("abc"));

    // Presets of other effect types are not offered; deleting removes the file.
    CHECK(stack.presetNames("destiny.blur").empty());
    REQUIRE(stack.deletePreset("uitest.alltypes", "強め"));
    CHECK(stack.presetNames("uitest.alltypes").empty());
    CHECK(stack.applyPreset(0, "強め") == false);
}


TEST_CASE("colour effects appear in their category and get generated controls", "[effects-ui][color-effects]")
{
    AppSession s;
    EffectsPanel panel(s);
    panel.resize(400, 1400);
    panel.show();
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    auto* add = child<QToolButton>(panel, QStringLiteral("fx.add"));
    for (const char* t : {"destiny.color", "destiny.colortone", "destiny.monochrome", "destiny.invert",
                          "destiny.colorshift", "destiny.colorrange"}) {
        INFO(t);
        QAction* a = add->menu()->findChild<QAction*>(QStringLiteral("fx.add.") + QString::fromLatin1(t));
        REQUIRE(a);
        CHECK(qobject_cast<QMenu*>(a->parent())->title() == QStringLiteral("色調・色彩"));
        a->trigger();
    }
    REQUIRE(effectsOf(s).size() == 6);
    // Generated widgets: colour buttons, point editors, check boxes, sliders.
    CHECK(child<QSlider>(panel, QStringLiteral("fx.0.temperature.slider")));
    CHECK(child<ColorButton>(panel, QStringLiteral("fx.2.color")));
    CHECK(child<QDoubleSpinBox>(panel, QStringLiteral("fx.4.offsetR.x")));
    CHECK(child<KeyframeButton>(panel, QStringLiteral("fx.4.offsetB.y.key")));
    CHECK(child<ColorButton>(panel, QStringLiteral("fx.5.convertColor")));

    // Editing a colour is one undo step.
    const auto steps = s.history().size();
    emit child<ColorButton>(panel, QStringLiteral("fx.5.targetColor"))->colorChanged(0xFF00FF00u); // green
    CHECK(static_cast<std::uint32_t>(effectsOf(s)[5].value("targetColor")) == 0x00FF00FFu);
    CHECK(s.history().size() == steps + 1);
    s.undo();
    CHECK(static_cast<std::uint32_t>(effectsOf(s)[5].value("targetColor")) == 0xFF0000FFu);
    CHECK(child<ColorButton>(panel, QStringLiteral("fx.5.targetColor"))->color() == 0xFFFF0000u);
}





