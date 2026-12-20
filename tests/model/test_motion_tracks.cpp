// モーショントラッキング results in the model: checks, splitting, saving.

#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace destiny;
using namespace destiny::model;

namespace {

ClipId addVideo(Timeline& tl)
{
    REQUIRE(edit::addTrack(tl, TrackKind::Video, 0, "v"));
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Video;
    c.duration = 100;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, c, {}));
    return c.id;
}

MotionTrack sample()
{
    MotionTrack t;
    t.id = Uuid::generate();
    t.name = "トラック 1";
    t.points[0] = {10, 20, 1.0};
    t.points[50] = {30, 40, 0.8};
    t.points[80] = {35, 45, 0.7};
    return t;
}

} // namespace

TEST_CASE("motion tracks: setting, checks, removing", "[tracking-model]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addVideo(tl);
    MotionTrack t = sample();
    REQUIRE(edit::setMotionTrack(tl, id, t));
    CHECK(tl.findClip(id)->motionTracks.size() == 1);
    t.points[90] = {1, 2, 0.9};
    REQUIRE(edit::setMotionTrack(tl, id, t)); // same id: replaced
    CHECK(tl.findClip(id)->motionTracks.size() == 1);
    CHECK(tl.findClip(id)->motionTracks[0].points.size() == 4);
    MotionTrack bad = sample();
    bad.points[5] = {std::numeric_limits<double>::quiet_NaN(), 0, 1};
    CHECK_FALSE(edit::setMotionTrack(tl, id, bad));
    bad = sample();
    bad.patternSize = 2;
    CHECK_FALSE(edit::setMotionTrack(tl, id, bad));
    bad = sample();
    bad.points[5] = {0, 0, 1.5};
    CHECK_FALSE(edit::setMotionTrack(tl, id, bad));
    // Only video objects.
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.start = 200;
    text.duration = 10;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, text, {}));
    CHECK_FALSE(edit::setMotionTrack(tl, text.id, sample()));
    REQUIRE(edit::removeMotionTrack(tl, id, t.id));
    CHECK(tl.findClip(id)->motionTracks.empty());
    CHECK_FALSE(edit::removeMotionTrack(tl, id, t.id));
}

TEST_CASE("motion tracks stay with the picture when splitting and trimming", "[tracking-model]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addVideo(tl);
    REQUIRE(edit::setMotionTrack(tl, id, sample()));
    REQUIRE(edit::splitClips(tl, {id}, 40, {}));
    const Track& track = tl.tracks[0];
    REQUIRE(track.clips.size() == 2);
    const Clip& right = track.clips[1];
    REQUIRE(right.motionTracks.size() == 1);
    // Frame 50 of the original is frame 10 of the right part.
    CHECK(right.motionTracks[0].points.count(10) == 1);
    CHECK(right.motionTracks[0].points.at(10).x == 30.0);
}

TEST_CASE("motion tracks: saving and loading", "[tracking-model][serializer]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    const ClipId id = addVideo(tl);
    REQUIRE(edit::setMotionTrack(tl, id, sample()));
    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 18") != std::string::npos);
    CHECK(json.find("\"motionTracks\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline == tl);
    // Version 17 files (no tracks) still load.
    Project old;
    addVideo(old.mainScene().timeline);
    std::string v17 = serializeProject(old, {});
    v17.replace(v17.find("\"formatVersion\": 18"), 19, "\"formatVersion\": 17");
    const LoadResult o = parseProject(v17, {});
    INFO(o.error);
    REQUIRE(o.data);
    CHECK(o.data->scenes[0].timeline == old.mainScene().timeline);
}
