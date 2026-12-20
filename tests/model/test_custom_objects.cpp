// カスタムオブジェクト in the model: the generator of a custom clip, its
// values, keyframes, saving and the checks around it.

#include "destiny/model/Animate.h"
#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::model;

namespace {

/// Two test generators (the app registers the real ones with drawing code).
void registerTestGenerators()
{
    static const bool once = [] {
        for (const char* type : {"test.gen", "test.gen2"}) {
            EffectInfo i;
            i.type = type;
            i.name = std::string(type) == "test.gen" ? "テスト生成" : "テスト生成2";
            i.target = EffectTarget::Generator;
            EffectParamInfo n;
            n.key = "amount";
            n.label = "量";
            n.min = 0;
            n.max = 100;
            n.defaultValue = 10;
            EffectParamInfo b;
            b.key = "on";
            b.label = "オン";
            b.type = EffectParamType::Bool;
            b.max = 1;
            b.animatable = false;
            EffectParamInfo t;
            t.key = "label";
            t.label = "文字";
            t.type = EffectParamType::Text;
            t.defaultText = "abc";
            i.params = {n, b, t};
            REQUIRE(effectRegistry().add(i).empty());
        }
        return true;
    }();
    (void)once;
}

ClipId addCustom(Timeline& tl, const std::string& type = "test.gen")
{
    auto c = edit::makeCustomClip(type, 60);
    REQUIRE(c);
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, *c, {}));
    return c->id;
}

} // namespace

TEST_CASE("custom objects: a custom clip and its generator", "[custom]")
{
    registerTestGenerators();
    CHECK_FALSE(edit::makeCustomClip("destiny.unknown", 10));
    CHECK_FALSE(edit::makeCustomClip("test.gen", 0));
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addCustom(tl);
    const Clip* c = tl.findClip(id);
    REQUIRE(c);
    CHECK(c->kind == ClipKind::Custom);
    CHECK(isVisual(c->kind));
    CHECK(c->name == "テスト生成");
    REQUIRE(c->generator);
    CHECK(c->generator->value("amount") == 10.0);
    CHECK(c->generator->textValue("label") == "abc");

    // Plain values, range checked; texts.
    REQUIRE(edit::setGeneratorParam(tl, id, "amount", 42));
    CHECK(tl.findClip(id)->generator->value("amount") == 42.0);
    CHECK_FALSE(edit::setGeneratorParam(tl, id, "amount", 1000));
    CHECK_FALSE(edit::setGeneratorParam(tl, id, "nothing", 1));
    REQUIRE(edit::setGeneratorText(tl, id, "label", "こんにちは"));
    CHECK(tl.findClip(id)->generator->textValue("label") == "こんにちは");

    // Keyframes like effect parameters ("effect.<generator id>.<key>").
    const std::string path = param::effect(tl.findClip(id)->generator->id, "amount");
    REQUIRE(edit::setKeyframe(tl, id, path, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, id, path, {50, 100.0}));
    c = tl.findClip(id);
    CHECK(valueAt(*c, path, 25) == 50.0);
    CHECK(effectAt(*c->generator, 25).value("amount") == 50.0);
    CHECK(keyframeFrames(*c) == std::vector<std::int64_t>{0, 50});
    bool listed = false;
    for (const auto& a : animatableValues(*c)) {
        listed = listed || a.path == path;
    }
    CHECK(listed);
    CHECK_FALSE(edit::setKeyframe(tl, id, param::effect(c->generator->id, "on"), {0, 1.0})); // not animatable

    // Moving the clip keeps keyframes relative (they are clip-relative already).
    Clip moved = *c;
    shiftKeyframes(moved, 5);
    CHECK(moved.generator->animations.at("amount").keys.front().frame == 5);

    // Another kind: new values, the name follows.
    REQUIRE(edit::setGenerator(tl, id, "test.gen2"));
    CHECK(tl.findClip(id)->generator->type == "test.gen2");
    CHECK(tl.findClip(id)->name == "テスト生成2");
    CHECK(tl.findClip(id)->generator->animations.empty());
    CHECK_FALSE(edit::setGenerator(tl, id, "destiny.unknown"));
}

TEST_CASE("custom objects: generators are not effects, clips are checked", "[custom]")
{
    registerTestGenerators();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addCustom(tl);
    const EffectInfo* info = findEffectInfo("test.gen");
    REQUIRE(info);
    CHECK_FALSE(info->appliesTo(ClipKind::Custom));
    std::vector<Effect> chain;
    CHECK_FALSE(chain::add(chain, ClipKind::Custom, makeEffect(*info), 0)); // not in effect chains
    // Effects can be added to custom objects.
    const EffectInfo* visual = nullptr;
    for (const EffectInfo* e : effectRegistry().all()) {
        if (e->target == EffectTarget::Visual) {
            visual = e;
            break;
        }
    }
    if (visual) {
        CHECK(chain::add(chain, ClipKind::Custom, makeEffect(*visual), 0));
    }
    // A generator only on custom clips.
    Timeline bad = tl;
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.start = 100;
    REQUIRE(edit::insertClip(bad, bad.tracks[0].id, text, {}));
    CHECK(validateTimeline(bad));
    bad.tracks[0].clips.back().generator = makeEffect(*info);
    CHECK_FALSE(validateTimeline(bad)); // files with that are refused
    CHECK(validateTimeline(tl));
    CHECK_FALSE(edit::setGeneratorParam(tl, Uuid::generate(), "amount", 1));
    (void)id;
}

TEST_CASE("custom objects: saving and loading", "[custom][serializer]")
{
    registerTestGenerators();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addCustom(tl);
    REQUIRE(edit::setGeneratorParam(tl, id, "on", 1));
    REQUIRE(edit::setGeneratorText(tl, id, "label", "x,y"));
    REQUIRE(edit::setKeyframe(tl, id, param::effect(tl.findClip(id)->generator->id, "amount"), {3, 7.0}));
    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 18") != std::string::npos);
    CHECK(json.find("\"kind\": \"custom\"") != std::string::npos);
    CHECK(json.find("\"generator\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);

    // A generator this program does not know (a missing script) is kept as it is.
    std::string other = json;
    const auto at = other.find("\"test.gen\"");
    REQUIRE(at != std::string::npos);
    other.replace(at, 10, "\"script.gone\"");
    const LoadResult o = parseProject(other, {});
    INFO(o.error);
    REQUIRE(o.data);
    CHECK(o.data->scenes[0].timeline.findClip(id)->generator->type == "script.gone");
}
