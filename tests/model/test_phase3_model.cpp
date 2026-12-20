// 追加開発 Phase 3 in the model: Null objects, parents, following a path,
// expressions; their checks and saving.

#include "destiny/model/Animate.h"
#include "destiny/model/EffectChain.h"
#include "destiny/model/EffectRegistry.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::model;

namespace {

/// The engine registers the real shape descriptor; a stand-in for the model alone.
void registerShapeStandIn()
{
    static const bool once = [] {
        if (!findEffectInfo(effect_type::kShape)) {
            EffectInfo i;
            i.type = effect_type::kShape;
            i.name = "シェイプ";
            i.target = EffectTarget::Generator;
            EffectParamInfo w;
            w.key = "width";
            w.label = "幅";
            w.max = 1000;
            w.defaultValue = 400;
            i.params = {w};
            REQUIRE(effectRegistry().add(i).empty());
        }
        return true;
    }();
    (void)once;
}

/// Four video tracks at the top (the default project has audio tracks too).
void videoTracks(Timeline& tl)
{
    for (int i = 0; i < 4; ++i) {
        REQUIRE(edit::addTrack(tl, TrackKind::Video, 0, "v" + std::to_string(i)));
    }
}

ClipId insert(Timeline& tl, Clip c, std::size_t track = 0)
{
    REQUIRE(edit::insertClip(tl, tl.tracks[track].id, c, {}));
    return c.id;
}

ClipId addText(Timeline& tl, std::size_t track, std::int64_t start = 0)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = "t";
    c.start = start;
    c.duration = 60;
    return insert(tl, c, track);
}

} // namespace

TEST_CASE("null objects", "[phase3-model]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const Clip n = edit::makeNullClip(90);
    CHECK(n.kind == ClipKind::Null);
    CHECK(isVisual(n.kind)); // it has a placement
    CHECK(n.duration == 90);
    const ClipId id = insert(tl, n);
    // A placement with keyframes, but no effects or scene changes.
    REQUIRE(edit::setKeyframe(tl, id, param::kRotation, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, id, param::kRotation, {30, 90.0}));
    CHECK(valueAt(*tl.findClip(id), param::kRotation, 15) == 45.0);
    const Effect blur = makeEffect(*findEffectInfo(effect_type::kBlur));
    CHECK_FALSE(edit::addEffect(tl, id, blur, 0));
    CHECK(toString(ClipKind::Null) == std::string("null"));
    CHECK(clipKindFromString("null") == ClipKind::Null);
}

TEST_CASE("parents: setting, loops refused", "[phase3-model]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId a = addText(tl, 0);
    const ClipId b = addText(tl, 1);
    const ClipId n = insert(tl, edit::makeNullClip(60), 2);
    REQUIRE(edit::setParent(tl, a, n));
    REQUIRE(edit::setParent(tl, b, a));
    CHECK(tl.findClip(b)->parent == a);
    // Itself, a descendant: refused (no loops).
    CHECK_FALSE(edit::setParent(tl, a, a));
    CHECK_FALSE(edit::setParent(tl, n, b));
    CHECK(edit::wouldCycle(tl, n, b));
    CHECK_FALSE(edit::wouldCycle(tl, b, n));
    // Removing it.
    REQUIRE(edit::setParent(tl, b, std::nullopt));
    CHECK_FALSE(tl.findClip(b)->parent);
    // A missing parent object.
    CHECK_FALSE(edit::setParent(tl, b, Uuid::generate()));
}

TEST_CASE("following a path and its progress", "[phase3-model]")
{
    registerShapeStandIn();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId text = addText(tl, 0);
    auto shape = edit::makeCustomClip(effect_type::kShape, 60);
    REQUIRE(shape);
    const ClipId sid = insert(tl, *shape, 1);
    PathFollow f;
    f.path = sid;
    f.orient = true;
    f.progress = 25;
    REQUIRE(edit::setPathFollow(tl, text, f));
    CHECK(tl.findClip(text)->pathFollow == f);
    // Only shapes are paths, not itself; progress 0..100.
    PathFollow bad = f;
    bad.path = text;
    CHECK_FALSE(edit::setPathFollow(tl, text, bad));
    bad = f;
    bad.progress = 120;
    CHECK_FALSE(edit::setPathFollow(tl, text, bad));
    // The progress is animatable, listed while following.
    const Clip* c = tl.findClip(text);
    CHECK(animatableInfo(*c, param::kPathProgress));
    REQUIRE(edit::setKeyframe(tl, text, param::kPathProgress, {0, 0.0}));
    REQUIRE(edit::setKeyframe(tl, text, param::kPathProgress, {40, 100.0}));
    CHECK(valueAt(*tl.findClip(text), param::kPathProgress, 10) == 25.0);
    bool listed = false;
    for (const auto& a : animatableValues(*tl.findClip(text))) {
        listed = listed || a.path == param::kPathProgress;
    }
    CHECK(listed);
}

TEST_CASE("expressions: setting and removing", "[phase3-model]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId id = addText(tl, 0);
    REQUIRE(edit::setExpression(tl, id, param::kRotation, "time * 90"));
    CHECK(tl.findClip(id)->expressions.at(param::kRotation) == "time * 90");
    // Unknown values are refused; blank code removes.
    CHECK_FALSE(edit::setExpression(tl, id, "transform.nothing", "1"));
    CHECK_FALSE(edit::setExpression(tl, id, param::kCameraX, "1")); // not a camera
    REQUIRE(edit::setExpression(tl, id, param::kRotation, "  \n"));
    CHECK(tl.findClip(id)->expressions.empty());
    CHECK_FALSE(edit::setExpression(tl, id, param::kX, std::string(70000, 'a')));
}

TEST_CASE("phase 3: saving and loading, older files", "[phase3-model][serializer]")
{
    registerShapeStandIn();
    Project p;
    Timeline& tl = p.mainScene().timeline;
    videoTracks(tl);
    const ClipId text = addText(tl, 0);
    const ClipId n = insert(tl, edit::makeNullClip(60), 1);
    auto shape = edit::makeCustomClip(effect_type::kShape, 60);
    REQUIRE(shape);
    const ClipId sid = insert(tl, *shape, 2);
    REQUIRE(edit::setParent(tl, text, n));
    PathFollow f;
    f.path = sid;
    f.progress = 40;
    f.orient = true;
    const ClipId other = addText(tl, 3);
    REQUIRE(edit::setPathFollow(tl, other, f));
    REQUIRE(edit::setExpression(tl, text, param::kY, "value + wiggle(2, 10)"));
    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 17") != std::string::npos);
    CHECK(json.find("\"kind\": \"null\"") != std::string::npos);
    CHECK(json.find("\"parent\"") != std::string::npos);
    CHECK(json.find("\"pathFollow\"") != std::string::npos);
    CHECK(json.find("\"expressions\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);

    // A version 16 file without the new fields loads unchanged.
    Project old;
    videoTracks(old.mainScene().timeline);
    addText(old.mainScene().timeline, 0);
    std::string v16 = serializeProject(old, {});
    CHECK(v16.find("\"parent\"") == std::string::npos);
    CHECK(v16.find("\"expressions\"") == std::string::npos);
    v16.replace(v16.find("\"formatVersion\": 17"), 19, "\"formatVersion\": 16");
    const LoadResult o = parseProject(v16, {});
    INFO(o.error);
    REQUIRE(o.data);
    CHECK(o.data->scenes[0].timeline == old.mainScene().timeline);

    // A clip naming itself as its parent is refused when loading.
    std::string selfParent = json;
    const std::string textId = text.toString();
    const auto at = selfParent.find("\"parent\": \"" + n.toString() + "\"");
    REQUIRE(at != std::string::npos);
    selfParent.replace(at, 11 + n.toString().size() + 1, "\"parent\": \"" + textId + "\"");
    CHECK_FALSE(parseProject(selfParent, {}).data);
}
