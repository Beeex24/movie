#include "destiny/model/Animate.h"
#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectPreset.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/ProjectSerializer.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <random>
#include <thread>

using namespace destiny;
using namespace destiny::model;

namespace {

/// A descriptor using every parameter type, registered once for these tests.
const EffectInfo& allTypes()
{
    static const EffectInfo* info = [] {
        EffectInfo i;
        i.type = "test.alltypes";
        i.name = "全種類";
        i.description = "テスト用：すべての型のパラメータ";
        i.category = EffectCategory::Special;
        EffectParamInfo n;
        n.key = "amount";
        n.label = "量";
        n.min = 0;
        n.max = 10;
        n.defaultValue = 5;
        EffectParamInfo in = n;
        in.key = "count";
        in.label = "回数";
        in.type = EffectParamType::Integer;
        in.defaultValue = 3;
        EffectParamInfo b;
        b.key = "flag";
        b.label = "フラグ";
        b.type = EffectParamType::Bool;
        EffectParamInfo ch;
        ch.key = "mode";
        ch.label = "方式";
        ch.type = EffectParamType::Choice;
        ch.choices = {"Sin", "Triangle", "Sawtooth"};
        ch.defaultValue = 1;
        EffectParamInfo col;
        col.key = "tint";
        col.label = "色";
        col.type = EffectParamType::Color;
        col.defaultValue = 0xFF8000FF;
        EffectParamInfo pt;
        pt.key = "center";
        pt.label = "中心";
        pt.type = EffectParamType::Point;
        pt.min = -1000;
        pt.max = 1000;
        pt.defaultValue = 10;
        pt.defaultY = -20;
        EffectParamInfo tx;
        tx.key = "caption";
        tx.label = "文字";
        tx.type = EffectParamType::Text;
        tx.defaultText = "こんにちは";
        i.params = {n, in, b, ch, col, pt, tx};
        const std::string err = effectRegistry().add(i);
        REQUIRE(err.empty());
        return effectRegistry().find("test.alltypes");
    }();
    return *info;
}

Clip clipOf(ClipKind kind)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.duration = 90;
    if (kind == ClipKind::Text) {
        c.text = "x";
    } else {
        c.asset = Uuid::generate();
    }
    return c;
}

EditContext ctx()
{
    EditContext c;
    c.frameRate = FrameRate::fps30();
    c.assetDuration = [](const AssetId&) { return std::optional<Time>(*Time::fromSeconds(100)); };
    return c;
}

} // namespace

TEST_CASE("registry: validation, lookup, search", "[effect-system]")
{
    const EffectInfo& info = allTypes();
    CHECK(findEffectInfo("test.alltypes") == &info);
    CHECK(effectRegistry().size() >= 9); // 8 built-in + this one

    // Pointers stay valid while more effects are registered.
    const EffectInfo* before = findEffectInfo("destiny.blur");
    EffectInfo extra;
    extra.type = "test.extra";
    extra.name = "追加";
    REQUIRE(effectRegistry().add(extra).empty());
    CHECK(findEffectInfo("destiny.blur") == before);
    CHECK_FALSE(effectRegistry().add(extra).empty()); // duplicate id

    // Invalid descriptors are refused with a reason.
    EffectInfo bad = extra;
    bad.type = "noprefix";
    CHECK_FALSE(validateEffectInfo(bad).empty());
    bad = extra;
    bad.type = "test.bad";
    bad.name.clear();
    CHECK_FALSE(validateEffectInfo(bad).empty());
    bad = info;
    bad.type = "test.bad2";
    bad.params[0].defaultValue = 99; // outside 0..10
    CHECK_FALSE(validateEffectInfo(bad).empty());
    bad = info;
    bad.type = "test.bad3";
    bad.params[3].choices.clear();
    CHECK_FALSE(validateEffectInfo(bad).empty());
    bad = info;
    bad.type = "test.bad4";
    bad.params.push_back(bad.params[0]); // duplicate key
    CHECK_FALSE(validateEffectInfo(bad).empty());
    bad = info;
    bad.type = "test.bad5";
    bad.params[0].key = "a.b"; // dots are reserved for point components
    CHECK_FALSE(validateEffectInfo(bad).empty());

    // Search: name, description, id, category; target filter.
    auto names = [](const std::vector<const EffectInfo*>& v) {
        std::vector<std::string> out;
        for (auto* i : v) {
            out.push_back(i->type);
        }
        return out;
    };
    // "ぼかし": the effect named so first, then those in the category "ブラー・ぼかし".
    const auto blurMatches = names(effectRegistry().search("ぼかし"));
    REQUIRE(blurMatches.size() >= 2);
    CHECK(blurMatches.front() == "destiny.blur");
    for (const EffectInfo* i : effectCatalog()) { // the whole category is found (descriptions may add others)
        if (i->category == EffectCategory::Blur) {
            CHECK(std::find(blurMatches.begin(), blurMatches.end(), i->type) != blurMatches.end());
        }
    }
    const auto blurCategory = names(effectRegistry().search("ブラー・ぼかし"));
    CHECK(std::find(blurCategory.begin(), blurCategory.end(), "destiny.sharpen") != blurCategory.end());
    CHECK(names(effectRegistry().search("RADIALBLUR")) == std::vector<std::string>{"destiny.radialblur"}); // ids, any case
    CHECK(names(effectRegistry().search("", EffectTarget::Audio)) == std::vector<std::string>{"destiny.volume"});
    CHECK(effectRegistry().search("存在しない名前").empty());

    // Every built-in effect has a description and a real category.
    for (const EffectInfo* i : effectCatalog()) {
        if (i->type.rfind("destiny.", 0) == 0) {
            INFO(i->type);
            CHECK_FALSE(i->description.empty());
            CHECK((i->category != EffectCategory::Other || i->target == EffectTarget::Generator));
        }
    }
    CHECK(allCategories().size() == 9);
    CHECK(std::string(categoryName(EffectCategory::Light)) == "光・発光");
}

TEST_CASE("parameter types: storage, defaults, checks", "[effect-system]")
{
    const EffectInfo& info = allTypes();
    const Effect e = makeEffect(info);
    CHECK(e.value("amount") == 5);
    CHECK(e.value("count") == 3);
    CHECK(e.value("flag") == 0);
    CHECK(e.value("mode") == 1);
    CHECK(e.value("tint") == static_cast<double>(0xFF8000FF));
    CHECK(e.value("center.x") == 10);
    CHECK(e.value("center.y") == -20);
    CHECK(e.textValue("caption") == "こんにちは");
    CHECK(info.paramForNumericKey("center.y")->key == "center");
    CHECK(info.param("center")->keyframeable());
    CHECK(info.param("count")->keyframeable());
    CHECK_FALSE(info.param("mode")->keyframeable());
    CHECK_FALSE(info.param("tint")->keyframeable());
    CHECK_FALSE(info.param("caption")->keyframeable());

    const EffectParamInfo& count = *info.param("count");
    CHECK(checkParamValue(count, 4).empty());
    CHECK_FALSE(checkParamValue(count, 4.5).empty()); // integers only
    const EffectParamInfo& mode = *info.param("mode");
    CHECK(checkParamValue(mode, 2).empty());
    CHECK_FALSE(checkParamValue(mode, 3).empty()); // only 3 choices
    CHECK(checkParamValue(*info.param("tint"), 4294967295.0).empty());
    CHECK_FALSE(checkParamValue(*info.param("tint"), -1).empty());

    CHECK(colorToString(0x12AB34FF) == "#12AB34FF");
    CHECK(colorFromString("#12ab34ff") == 0x12AB34FFu);
    CHECK_FALSE(colorFromString("12AB34FF"));
    CHECK_FALSE(colorFromString("#12AB34"));

    // Loading repairs values per type.
    Effect broken = e;
    broken.params["count"] = 7.6;
    broken.params["mode"] = 9;
    broken.params.erase("center.y");
    broken.text.erase("caption");
    normalizeEffect(broken);
    CHECK(broken.value("count") == 8);
    CHECK(broken.value("mode") == 2);
    CHECK(broken.value("center.y") == -20);
    CHECK(broken.textValue("caption") == "こんにちは");
}

TEST_CASE("effect chain: add, duplicate, move, enable, values, reset, rename, presets", "[effect-system]")
{
    const EffectInfo& info = allTypes();
    std::vector<Effect> chain;
    const Effect a = makeEffect(info);
    const Effect b = makeEffect(*findEffectInfo(effect_type::kBlur));
    REQUIRE(chain::add(chain, ClipKind::Video, a, 0));
    REQUIRE(chain::add(chain, ClipKind::Video, b, 5));
    CHECK_FALSE(chain::add(chain, ClipKind::Audio, makeEffect(info), 0)); // visual effect on audio
    CHECK_FALSE(chain::add(chain, ClipKind::Video, a, 0));                // same id twice

    // The same effect type may be used several times: duplicate.
    const EffectId copy = Uuid::generate();
    REQUIRE(chain::setParam(chain, a.id, "amount", 7.5));
    REQUIRE(chain::duplicate(chain, a.id, copy));
    REQUIRE(chain.size() == 3);
    CHECK(chain[1].id == copy);
    CHECK(chain[1].type == a.type);
    CHECK(chain[1].value("amount") == 7.5);
    CHECK_FALSE(chain::duplicate(chain, a.id, copy)); // id taken

    REQUIRE(chain::move(chain, b.id, 0));
    CHECK(chain::indexOf(chain, b.id) == 0);
    REQUIRE(chain::setEnabled(chain, copy, false));
    CHECK_FALSE(chain[2].enabled);

    // Values of every type.
    REQUIRE(chain::setParam(chain, a.id, "center.x", 300));
    REQUIRE(chain::setParam(chain, a.id, "mode", 2));
    REQUIRE(chain::setParam(chain, a.id, "tint", static_cast<double>(0x00FF00FF)));
    REQUIRE(chain::setText(chain, a.id, "caption", "テロップ"));
    CHECK_FALSE(chain::setParam(chain, a.id, "center.z", 1));
    CHECK_FALSE(chain::setParam(chain, a.id, "count", 1.5));
    CHECK_FALSE(chain::setText(chain, a.id, "amount", "x")); // not a text parameter
    CHECK_FALSE(chain::setParam(chain, Uuid::generate(), "amount", 1));

    REQUIRE(chain::rename(chain, a.id, "  主役の色  "));
    CHECK(chain[1].name == "主役の色");

    // Presets: save the values, apply them to another instance.
    const EffectPreset preset = presetFromEffect(chain[1], "お気に入り", "説明");
    REQUIRE(chain::reset(chain, a.id));
    CHECK(chain[1].value("center.x") == 10);
    CHECK(chain[1].textValue("caption") == "こんにちは");
    CHECK(chain[1].name == "主役の色"); // reset keeps name and enabled state
    REQUIRE(chain::applyPreset(chain, copy, preset));
    CHECK(chain[2].value("center.x") == 300);
    CHECK(chain[2].value("mode") == 2);
    CHECK(chain[2].textValue("caption") == "テロップ");
    CHECK_FALSE(chain[2].enabled); // presets do not touch enabled
    CHECK_FALSE(chain::applyPreset(chain, b.id, preset)); // other effect type

    // A preset from an older/newer effect version: unknown keys ignored, values clamped.
    EffectPreset odd = preset;
    odd.params["removed"] = 1;
    odd.params["amount"] = 999;
    REQUIRE(chain::applyPreset(chain, copy, odd));
    CHECK(chain[2].value("amount") == 10);
    CHECK(chain[2].params.count("removed") == 0);

    REQUIRE(chain::remove(chain, a.id));
    CHECK(chain.size() == 2);
}

TEST_CASE("timeline edits use the chain and honour locked tracks; keyframes on point components", "[effect-system]")
{
    Timeline tl = defaultTimeline();
    Clip c = clipOf(ClipKind::Video);
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, c, ctx()));
    const Effect a = makeEffect(allTypes());
    REQUIRE(edit::addEffect(tl, c.id, a, 0));
    EffectId copy;
    REQUIRE(edit::duplicateEffect(tl, c.id, a.id, &copy));
    CHECK(tl.findClip(c.id)->effects[1].id == copy);
    REQUIRE(edit::setEffectText(tl, c.id, a.id, "caption", "A"));
    REQUIRE(edit::renameEffect(tl, c.id, a.id, "名前"));

    // A point component is keyframeable like any number.
    const std::string path = param::effect(a.id, "center.y");
    REQUIRE(edit::setKeyframe(tl, c.id, path, {0, 0.0, Interpolation::Linear}));
    REQUIRE(edit::setKeyframe(tl, c.id, path, {10, 100.0, Interpolation::Linear}));
    CHECK(effectAt(tl.findClip(c.id)->effects[0], 5).value("center.y") == 50.0);
    CHECK_FALSE(edit::setKeyframe(tl, c.id, param::effect(a.id, "mode"), {0, 1.0, Interpolation::Linear}));
    bool listed = false;
    for (const auto& v : animatableValues(*tl.findClip(c.id))) {
        listed = listed || (v.path == path && v.label.find(" Y") != std::string::npos);
    }
    CHECK(listed);
    REQUIRE(edit::resetEffect(tl, c.id, a.id));
    CHECK(tl.findClip(c.id)->effects[0].animations.empty());

    REQUIRE(edit::setTrackLocked(tl, tl.tracks[0].id, true));
    CHECK_FALSE(edit::duplicateEffect(tl, c.id, a.id));
    CHECK_FALSE(edit::resetEffect(tl, c.id, a.id));
    CHECK_FALSE(edit::renameEffect(tl, c.id, a.id, "x"));
    CHECK(validateTimeline(tl));
}

TEST_CASE("v6 files keep names, text and colours; presets round-trip on disk", "[effect-system][serializer]")
{
    Project p;
    Clip c = clipOf(ClipKind::Text);
    Effect e = makeEffect(allTypes());
    e.name = "色づけ";
    e.params["tint"] = static_cast<double>(0x0080FFFF);
    e.text["caption"] = "改行\nと \"引用符\"";
    e.params["flag"] = 1;
    c.effects = {e};
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, c, ctx()));
    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"tint\": \"#0080FFFF\"") != std::string::npos); // readable colours
    CHECK(json.find("\"flag\": true") != std::string::npos);
    CHECK(json.find("\"name\": \"色づけ\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.tracks[0].clips[0].effects[0] == e);

    std::string badColor = json;
    badColor.replace(badColor.find("#0080FFFF"), 9, "#XYZ");
    CHECK_FALSE(parseProject(badColor, {}).data);

    // Presets on disk (names with characters Windows does not allow in file names).
    std::mt19937_64 rng(std::random_device{}());
    const auto dir = std::filesystem::temp_directory_path() / ("destiny_presets_" + std::to_string(rng()));
    const EffectPreset preset = presetFromEffect(e, "夕焼け: 強め/青?", "メモ");
    REQUIRE(savePreset(dir, preset).empty());
    EffectPreset second = preset;
    second.name = "A";
    REQUIRE(savePreset(dir, second).empty());
    const auto loaded = loadPresets(dir, e.type);
    REQUIRE(loaded.size() == 2);
    CHECK(loaded[0].name == "A"); // sorted by name
    CHECK(loaded[1] == preset);
    CHECK(loadPresets(dir, "destiny.blur").empty());
    REQUIRE(deletePreset(dir, e.type, "A").empty());
    CHECK(loadPresets(dir, e.type).size() == 1);
    CHECK_FALSE(presetFromJson("{}"));
    CHECK_FALSE(presetFromJson("not json"));
    CHECK(presetFileName("a:b") == "a_b.json");
    CHECK(presetFileName("end.") == "end_.json");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("registry can be read while effects are registered", "[effect-system][threads]")
{
    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&] {
            while (!stop) {
                for (const EffectInfo* i : effectRegistry().search("")) {
                    (void)i->name.size(); // descriptors stay valid
                }
                (void)findEffectInfo("destiny.blur");
            }
        });
    }
    for (int n = 0; n < 50; ++n) {
        EffectInfo i;
        i.type = "threadtest.e" + std::to_string(n);
        i.name = "e";
        CHECK(effectRegistry().add(i).empty());
    }
    stop = true;
    for (auto& t : readers) {
        t.join();
    }
    CHECK(findEffectInfo("threadtest.e49"));
}

TEST_CASE("transitions: set, length, values, split and trim, file format", "[effect-system][transitions]")
{
    Timeline tl = defaultTimeline();
    Clip a = clipOf(ClipKind::Text);
    a.start = 0;
    a.duration = 30;
    Clip b = clipOf(ClipKind::Text);
    b.start = 30;
    b.duration = 60;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, a, ctx()));
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, b, ctx()));
    const EffectInfo* wipe = findEffectInfo(effect_type::kTransitionWipe);
    REQUIRE(wipe);
    Transition t;
    t.effect = makeEffect(*wipe);
    t.duration = 15;
    REQUIRE(edit::setTransition(tl, b.id, t));
    CHECK(tl.findClip(b.id)->transitionIn == t);

    // Refused: an effect that is not a transition, too long, too short, audio clips.
    Transition bad = t;
    bad.effect = makeEffect(*findEffectInfo(effect_type::kBlur));
    CHECK_FALSE(edit::setTransition(tl, b.id, bad));
    bad = t;
    bad.duration = 61;
    CHECK_FALSE(edit::setTransition(tl, b.id, bad));
    CHECK_FALSE(edit::setTransitionDuration(tl, b.id, 0));
    REQUIRE(edit::setTransitionDuration(tl, b.id, 20));
    CHECK(tl.findClip(b.id)->transitionIn->duration == 20);
    Timeline withAudio = tl;
    Clip au = clipOf(ClipKind::Audio);
    REQUIRE(edit::insertClip(withAudio, withAudio.tracks[2].id, au, ctx())); // first audio track
    CHECK_FALSE(edit::setTransition(withAudio, au.id, t));

    // Values are checked like effect parameters.
    REQUIRE(edit::setTransitionParam(tl, b.id, "feather", 100));
    CHECK(tl.findClip(b.id)->transitionIn->effect.value("feather") == 100);
    CHECK_FALSE(edit::setTransitionParam(tl, b.id, "feather", -5));
    CHECK_FALSE(edit::setTransitionParam(tl, b.id, "direction", 9));
    CHECK_FALSE(edit::setTransitionParam(tl, a.id, "feather", 1)); // a has none

    // Split: the left part keeps it (shortened if needed), the new cut gets none.
    std::vector<ClipId> made;
    REQUIRE(edit::splitClips(tl, {b.id}, 40, ctx(), &made));
    CHECK(tl.findClip(b.id)->transitionIn->duration == 10);
    REQUIRE(made.size() == 1);
    CHECK_FALSE(tl.findClip(made[0])->transitionIn);
    CHECK(validateTimeline(tl));

    // Remove.
    REQUIRE(edit::setTransition(tl, b.id, std::nullopt));
    CHECK_FALSE(tl.findClip(b.id)->transitionIn);
    REQUIRE(edit::setTransition(tl, b.id, Transition{makeEffect(*wipe), 5}));

    // Locked tracks.
    REQUIRE(edit::setTrackLocked(tl, tl.tracks[0].id, true));
    CHECK_FALSE(edit::setTransitionDuration(tl, b.id, 3));
    CHECK_FALSE(edit::setTransition(tl, b.id, std::nullopt));
    REQUIRE(edit::setTrackLocked(tl, tl.tracks[0].id, false));

    // Saved and loaded (format 7); a v6 file without transitions still loads.
    Project p;
    p.mainScene().timeline = tl;
    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"transitionIn\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);
    // Unknown transition types are kept as they are.
    std::string unknown = json;
    unknown.replace(unknown.find("destiny.transition.wipe"), std::string("destiny.transition.wipe").size(),
                    "vendor.future");
    const LoadResult u = parseProject(unknown, {});
    REQUIRE(u.data);
    CHECK(u.data->scenes[0].timeline.findClip(b.id)->transitionIn->effect.type == "vendor.future");
    // A transition slot holding an ordinary effect is a broken file.
    std::string wrong = json;
    wrong.replace(wrong.find("destiny.transition.wipe"), std::string("destiny.transition.wipe").size(),
                  "destiny.blur");
    CHECK_FALSE(parseProject(wrong, {}).data);
}
