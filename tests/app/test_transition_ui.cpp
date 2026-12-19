// シーンチェンジ: the panel section and the rendered result.

#include "AppSession.h"
#include "effects/EffectsPanel.h"
#include "effects/TransitionView.h"
#include "preview/FrameRenderer.h"
#include "timeline/TimelineController.h"

#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::ui;

namespace {

template <typename T>
T* child(QWidget& w, const QString& name)
{
    QApplication::processEvents();
    auto* found = w.findChild<T*>(name);
    INFO(name.toStdString());
    REQUIRE(found);
    return found;
}

int indexOfType(QComboBox* combo, const char* type)
{
    return combo->findData(QString::fromLatin1(type));
}

/// Text clip with a solid background of the given colour (0xAARRGGBB).
void colourText(AppSession& s, const model::ClipId& id, std::uint32_t argb)
{
    REQUIRE(s.editTimeline(QStringLiteral("style"), [&](model::Timeline& tl) {
        const model::Clip* c = tl.findClip(id);
        model::TextStyle st = c->textStyle;
        st.background = true;
        st.backgroundColor = argb;
        st.backgroundPadding = 200;
        return model::edit::setText(tl, id, c->text, st);
    }));
}

} // namespace

TEST_CASE("transition panel: choose, length, values, undo, lock; the preview mixes both clips", "[transitions-ui]")
{
    AppSession s; // 30 fps
    EffectsPanel panel(s);
    panel.resize(400, 1200);
    panel.show();
    auto& tc = s.timelineController();
    const auto track = s.timeline().tracks[0].id;
    REQUIRE(tc.addTextClip(track, 0));
    const auto a = s.timeline().tracks[0].clips[0];
    REQUIRE(tc.addTextClip(track, a.end()));
    const auto bId = s.timeline().tracks[0].clips[1].id;
    tc.select({bId});
    TransitionView* view = panel.transitionView();
    REQUIRE(view->isVisible());
    auto* type = child<QComboBox>(panel, QStringLiteral("fxt.type"));
    CHECK(type->currentIndex() == 0); // なし
    CHECK_FALSE(child<QDoubleSpinBox>(panel, QStringLiteral("fxt.duration"))->isEnabled());
    // Only transitions are offered (no effects).
    CHECK(indexOfType(type, "destiny.blur") < 0);
    REQUIRE(indexOfType(type, "destiny.transition.crossfade") > 0);

    const auto steps = s.history().size();
    type->setCurrentIndex(indexOfType(type, "destiny.transition.crossfade"));
    const auto& clipB = [&]() -> const model::Clip& { return *s.timeline().findClip(bId); };
    REQUIRE(clipB().transitionIn);
    CHECK(clipB().transitionIn->duration == 15); // half a second
    CHECK(s.history().size() == steps + 1);
    CHECK(child<QLabel>(panel, QStringLiteral("fxt.note"))->text().contains(QStringLiteral("直前のオブジェクト")));

    child<QDoubleSpinBox>(panel, QStringLiteral("fxt.duration"))->setValue(1.0);
    CHECK(clipB().transitionIn->duration == 30);

    // Another type: its own parameter editors (generated), the length is kept.
    type->setCurrentIndex(indexOfType(type, "destiny.transition.wipe"));
    CHECK(clipB().transitionIn->effect.type == "destiny.transition.wipe");
    CHECK(clipB().transitionIn->duration == 30);
    child<QComboBox>(panel, QStringLiteral("fxt.direction"))->setCurrentIndex(2);
    CHECK(clipB().transitionIn->effect.value("direction") == 2);
    child<QDoubleSpinBox>(panel, QStringLiteral("fxt.feather"))->setValue(80);
    CHECK(clipB().transitionIn->effect.value("feather") == 80);
    CHECK_FALSE(panel.findChild<QWidget*>(QStringLiteral("fxt.feather.key"))); // no keyframes for transitions
    s.undo();
    CHECK(clipB().transitionIn->effect.value("feather") == 40);
    CHECK(child<QDoubleSpinBox>(panel, QStringLiteral("fxt.feather"))->value() == 40);

    // Back to crossfade for the picture check.
    type->setCurrentIndex(indexOfType(type, "destiny.transition.crossfade"));
    colourText(s, a.id, 0xFFFF0000);
    colourText(s, bId, 0xFF0000FF);
    FrameRenderer renderer;
    auto centre = [&](std::int64_t frame) {
        const RgbaImage img = renderer.render(render::buildFramePlan(s.project(), frame, 480, 270), {});
        const std::uint8_t* p = img.pixel(240, 95); // on the background, above the letters
        return std::array<int, 3>{p[0], p[1], p[2]};
    };
    const std::int64_t start = clipB().start;
    const auto before = centre(start - 1);
    CHECK(before[0] > 240);
    CHECK(before[2] < 15);
    const auto mid = centre(start + 15); // progress (15 + 0.5) / 30 ~ 0.52
    CHECK(std::abs(mid[0] - 122) <= 6);
    CHECK(std::abs(mid[2] - 132) <= 6);
    const auto after = centre(start + 30);
    CHECK(after[2] > 240);
    CHECK(after[0] < 15);

    // Remove; locked tracks are read-only.
    type->setCurrentIndex(0);
    CHECK_FALSE(clipB().transitionIn);
    REQUIRE(tc.setTrackLocked(track, true));
    CHECK_FALSE(child<QComboBox>(panel, QStringLiteral("fxt.type"))->isEnabled());
    REQUIRE(tc.setTrackLocked(track, false));

    // Not for audio objects.
    tc.clearSelection();
    CHECK_FALSE(view->isVisibleTo(&panel));
}
