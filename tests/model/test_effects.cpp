#include "destiny/model/EffectRegistry.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using namespace destiny;
using namespace destiny::model;

namespace {

const FrameRate kRate = FrameRate::fps30();

EditContext ctx()
{
    EditContext c;
    c.frameRate = kRate;
    c.assetDuration = [](const AssetId&) { return std::optional<Time>(*Time::fromSeconds(10)); };
    return c;
}

Clip clip(ClipKind kind, std::int64_t start)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.start = start;
    c.duration = 60;
    if (kind != ClipKind::Text) {
        c.asset = Uuid::generate();
    }
    return c;
}

Effect effectOf(const char* type)
{
    const EffectInfo* info = findEffectInfo(type);
    REQUIRE(info);
    return makeEffect(*info);
}

struct Fixture {
    Timeline tl = defaultTimeline();
    ClipId video;
    ClipId audio;
    Fixture()
    {
        Clip v = clip(ClipKind::Video, 0);
        Clip a = clip(ClipKind::Audio, 0);
        video = v.id;
        audio = a.id;
        REQUIRE(edit::insertClip(tl, tl.tracks[0].id, v, ctx()));
        REQUIRE(edit::insertClip(tl, tl.tracks[2].id, a, ctx()));
    }
    const std::vector<Effect>& effects(const ClipId& id) const { return tl.findClip(id)->effects; }
};

} // namespace

TEST_CASE("catalog describes every built-in effect consistently", "[effects]")
{
    std::set<std::string> types;
    for (const EffectInfo* infoPtr : effectCatalog()) {
        const EffectInfo& info = *infoPtr;
        INFO(info.type);
        CHECK(types.insert(info.type).second);
        CHECK_FALSE(info.name.empty());
        CHECK(info.version >= 1);
        CHECK(validateEffectInfo(info).empty());
        const Effect e = makeEffect(info);
        CHECK_FALSE(e.id.isNull());
        std::size_t numeric = 0;
        for (const auto& p : info.params) {
            CHECK(p.step > 0);
            numeric += p.numericKeys().size();
        }
        CHECK(e.params.size() == numeric);
    }
    // Everything the spec lists for the first version.
    for (const char* t : {effect_type::kColor, effect_type::kBlur, effect_type::kSharpen, effect_type::kCrop,
                          effect_type::kScale, effect_type::kRotate, effect_type::kFade, effect_type::kVolume}) {
        CHECK(findEffectInfo(t));
    }
    const EffectInfo* color = findEffectInfo(effect_type::kColor);
    for (const char* key : {"brightness", "contrast", "saturation", "gamma", "hue"}) {
        CHECK(color->param(key));
    }
    CHECK_FALSE(findEffectInfo("vendor.unknown"));
    CHECK(findEffectInfo(effect_type::kVolume)->appliesTo(ClipKind::Audio));
    CHECK_FALSE(findEffectInfo(effect_type::kVolume)->appliesTo(ClipKind::Text));
    CHECK(findEffectInfo(effect_type::kBlur)->appliesTo(ClipKind::Image));
    CHECK_FALSE(findEffectInfo(effect_type::kBlur)->appliesTo(ClipKind::Audio));
}

TEST_CASE("effect stack: add, reorder, enable, parameters, remove", "[effects]")
{
    Fixture f;
    const Effect blur = effectOf(effect_type::kBlur);
    const Effect color = effectOf(effect_type::kColor);
    const Effect crop = effectOf(effect_type::kCrop);
    REQUIRE(edit::addEffect(f.tl, f.video, blur, 0));
    REQUIRE(edit::addEffect(f.tl, f.video, color, 99)); // clamped to the end
    REQUIRE(edit::addEffect(f.tl, f.video, crop, 0));
    REQUIRE(f.effects(f.video).size() == 3);
    CHECK(f.effects(f.video)[0].id == crop.id);
    CHECK(f.effects(f.video)[1].id == blur.id);
    CHECK(f.effects(f.video)[2].id == color.id);

    REQUIRE(edit::moveEffect(f.tl, f.video, crop.id, 2));
    CHECK(f.effects(f.video)[2].id == crop.id);
    REQUIRE(edit::moveEffect(f.tl, f.video, color.id, 0));
    CHECK(f.effects(f.video)[0].id == color.id);
    CHECK(f.effects(f.video)[1].id == blur.id);

    REQUIRE(edit::setEffectEnabled(f.tl, f.video, blur.id, false));
    CHECK_FALSE(f.effects(f.video)[1].enabled);

    REQUIRE(edit::setEffectParam(f.tl, f.video, blur.id, "radius", 42.5));
    CHECK(f.effects(f.video)[1].value("radius") == 42.5);
    REQUIRE(edit::setEffectParam(f.tl, f.video, blur.id, "fixedSize", 1.0));

    const Timeline before = f.tl;
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, blur.id, "radius", -1));         // below range
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, blur.id, "radius", 501));        // above range
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, blur.id, "radius", NAN));        // not finite
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, blur.id, "fixedSize", 0.5));     // bool
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, blur.id, "nope", 1));            // unknown key
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, Uuid::generate(), "radius", 1)); // unknown effect
    CHECK_FALSE(edit::addEffect(f.tl, f.video, blur, 0));                           // duplicate id
    CHECK_FALSE(edit::addEffect(f.tl, f.video, effectOf(effect_type::kVolume), 0)); // audio effect on video
    CHECK_FALSE(edit::addEffect(f.tl, f.audio, effectOf(effect_type::kBlur), 0));   // visual effect on audio
    Effect unknown = effectOf(effect_type::kBlur);
    unknown.type = "vendor.unknown";
    CHECK_FALSE(edit::addEffect(f.tl, f.video, unknown, 0));
    Effect bad = effectOf(effect_type::kColor);
    bad.params["gamma"] = 10.0;
    CHECK_FALSE(edit::addEffect(f.tl, f.video, bad, 0));
    CHECK(f.tl == before);

    Effect partial = effectOf(effect_type::kVolume);
    partial.params.clear();
    REQUIRE(edit::addEffect(f.tl, f.audio, partial, 0));
    CHECK(f.effects(f.audio)[0].value("gain") == 100.0); // defaults filled in

    REQUIRE(edit::removeEffect(f.tl, f.video, blur.id));
    CHECK(f.effects(f.video).size() == 2);
    CHECK_FALSE(edit::removeEffect(f.tl, f.video, blur.id));
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("effects on locked tracks cannot change; split and paste keep them", "[effects]")
{
    Fixture f;
    const Effect color = effectOf(effect_type::kColor);
    REQUIRE(edit::addEffect(f.tl, f.video, color, 0));
    std::vector<ClipId> created;
    REQUIRE(edit::splitClips(f.tl, {f.video}, 30, ctx(), &created));
    REQUIRE(created.size() == 1);
    CHECK(f.tl.findClip(created[0])->effects == f.effects(f.video));

    REQUIRE(edit::pasteClips(f.tl, copyClips(f.tl, {f.video}), 200, ctx(), &created));
    CHECK(f.tl.findClip(created[0])->effects.size() == 1);
    CHECK(validateTimeline(f.tl));

    REQUIRE(edit::setTrackLocked(f.tl, f.tl.tracks[0].id, true));
    CHECK_FALSE(edit::setEffectParam(f.tl, f.video, color.id, "hue", 10));
    CHECK_FALSE(edit::removeEffect(f.tl, f.video, color.id));
    CHECK_FALSE(edit::addEffect(f.tl, f.video, effectOf(effect_type::kBlur), 0));
}

TEST_CASE("effects are saved, loaded and unknown effects survive", "[effects][serializer]")
{
    Project p;
    Clip text = clip(ClipKind::Text, 0);
    text.text = "abc";
    Effect blur = effectOf(effect_type::kBlur);
    blur.params["radius"] = 12.25;
    blur.params["fixedSize"] = 1.0;
    blur.enabled = false;
    Effect future = effectOf(effect_type::kColor);
    future.type = "vendor.future";
    future.version = 7;
    future.params = {{"strength", 3.5}};
    text.effects = {blur, future};
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, text, ctx()));

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"fixedSize\": true") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    const Clip& loaded = r.data->scenes[0].timeline.tracks[0].clips[0];
    REQUIRE(loaded.effects.size() == 2);
    CHECK(loaded.effects[0] == blur);
    CHECK(loaded.effects[1] == future); // kept as it was, for the app that knows it
}

TEST_CASE("loading repairs effect parameters and accepts v3 files", "[effects][serializer]")
{
    Project p;
    Clip v = clip(ClipKind::Text, 0);
    Effect color = effectOf(effect_type::kColor);
    v.effects = {color};
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[0].id, v, ctx()));
    std::string json = serializeProject(p, {});
    // Out-of-range gamma and a missing parameter are repaired.
    const auto g = json.find("\"gamma\": 1.0");
    REQUIRE(g != std::string::npos);
    json.replace(g, std::string("\"gamma\": 1.0").size(), "\"gamma\": 99.0");
    const auto h = json.find("\"hue\": 0.0,");
    REQUIRE(h != std::string::npos);
    json.erase(h, std::string("\"hue\": 0.0,").size());
    LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    const Effect& e = r.data->scenes[0].timeline.tracks[0].clips[0].effects[0];
    CHECK(e.value("gamma") == 4.0);
    CHECK(e.value("hue", -1) == 0.0);

    // A version 3 file has no "effects" at all.
    const auto fv = json.find("\"formatVersion\": 11");
    REQUIRE(fv != std::string::npos);
    json.replace(fv, std::string("\"formatVersion\": 11").size(), "\"formatVersion\": 3");
    const auto ef = json.find("\"effects\"");
    json.replace(ef, std::string("\"effects\"").size(), "\"unused\"");
    r = parseProject(json, {});
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.tracks[0].clips[0].effects.empty());
}
