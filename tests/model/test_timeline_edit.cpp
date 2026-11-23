#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace destiny;
using namespace destiny::model;

namespace {

const FrameRate kRate = FrameRate::fps30();
const AssetId kAsset = Uuid::generate();

EditContext ctx(std::optional<Time> assetLength = *Time::fromSeconds(10))
{
    EditContext c;
    c.frameRate = kRate;
    c.assetDuration = [assetLength](const AssetId&) { return assetLength; };
    return c;
}

Clip videoClip(std::int64_t start, std::int64_t duration, std::int64_t sourceInFrames = 0)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Video;
    c.asset = kAsset;
    c.start = start;
    c.duration = duration;
    c.sourceIn = *frameToTime(sourceInFrames, kRate);
    return c;
}

struct Fixture {
    Timeline tl = defaultTimeline(); // V1, V2, A1, A2
    TrackId v1 = tl.tracks[0].id;
    TrackId v2 = tl.tracks[1].id;
    TrackId a1 = tl.tracks[2].id;
    TrackId a2 = tl.tracks[3].id;

    ClipId add(const TrackId& track, Clip c)
    {
        const ClipId id = c.id;
        REQUIRE(edit::insertClip(tl, track, std::move(c), ctx()));
        return id;
    }
};

} // namespace

TEST_CASE("insert enforces kind, overlap, locks and source length", "[edit]")
{
    Fixture f;
    f.add(f.v1, videoClip(0, 30));
    CHECK_FALSE(edit::insertClip(f.tl, f.v1, videoClip(29, 10), ctx()));  // overlap
    CHECK(edit::insertClip(f.tl, f.v1, videoClip(30, 10), ctx()));        // touching is fine
    CHECK_FALSE(edit::insertClip(f.tl, f.a1, videoClip(100, 10), ctx())); // video on audio track
    CHECK_FALSE(edit::insertClip(f.tl, f.v2, videoClip(-1, 10), ctx()));  // negative start
    CHECK_FALSE(edit::insertClip(f.tl, f.v2, videoClip(0, 301), ctx()));  // longer than 10 s source
    CHECK(edit::insertClip(f.tl, f.v2, videoClip(0, 300), ctx()));
    REQUIRE(edit::setTrackLocked(f.tl, f.v2, true));
    const Timeline before = f.tl;
    CHECK_FALSE(edit::insertClip(f.tl, f.v2, videoClip(500, 10), ctx()));
    CHECK(f.tl == before); // failures never modify the timeline
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("move: time, track, collisions and linked clips", "[edit]")
{
    Fixture f;
    Clip v = videoClip(0, 30);
    Clip a = v;
    a.id = Uuid::generate();
    a.kind = ClipKind::Audio;
    const LinkId link = Uuid::generate();
    v.link = link;
    a.link = link;
    const ClipId vid = f.add(f.v1, v);
    const ClipId aid = f.add(f.a1, a);
    const ClipId blocker = f.add(f.v2, videoClip(100, 30));

    // Selecting the video selects its audio too.
    const auto group = withLinkedClips(f.tl, {vid});
    CHECK(group.size() == 2);

    // Move both 10 frames right, video one track down; audio stays on A1.
    REQUIRE(edit::moveClips(f.tl, group, 10, 1, TrackKind::Video));
    CHECK(f.tl.findTrack(f.v2)->clips.front().id == vid);
    CHECK(f.tl.findClip(vid)->start == 10);
    CHECK(f.tl.findClip(aid)->start == 10);
    CHECK(f.tl.findTrack(f.a1)->clips.front().id == aid);

    // Collision with the blocker is rejected atomically.
    const Timeline before = f.tl;
    CHECK_FALSE(edit::moveClips(f.tl, group, 70, 0, TrackKind::Video));
    CHECK(f.tl == before);
    // Cannot leave the track list or go before 0.
    CHECK_FALSE(edit::moveClips(f.tl, group, 0, 1, TrackKind::Video));
    CHECK_FALSE(edit::moveClips(f.tl, group, -11, 0, TrackKind::Video));
    // Moving clips past each other on the same track works when the result is valid.
    CHECK(edit::moveClips(f.tl, {blocker}, 100, 0, TrackKind::Video));
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("trim start/end adjusts source in-point and respects source length", "[edit]")
{
    Fixture f;
    const ClipId id = f.add(f.v1, videoClip(100, 60, 30)); // source frames 30..89

    REQUIRE(edit::trimStart(f.tl, id, 110, ctx()));
    const Clip* c = f.tl.findClip(id);
    CHECK(c->start == 110);
    CHECK(c->end() == 160);
    CHECK(c->sourceIn == *frameToTime(40, kRate));

    // Extending left is limited by the beginning of the source (frame 0 at timeline 70).
    CHECK(edit::trimStart(f.tl, id, 70, ctx()));
    CHECK(f.tl.findClip(id)->sourceIn == Time::zero());
    CHECK_FALSE(edit::trimStart(f.tl, id, 69, ctx()));

    // End: source has 300 frames; clip shows source 0.. -> max end = 70 + 300.
    CHECK(edit::trimEnd(f.tl, id, 370, ctx()));
    CHECK_FALSE(edit::trimEnd(f.tl, id, 371, ctx()));
    CHECK_FALSE(edit::trimEnd(f.tl, id, 70, ctx())); // zero length
    CHECK_FALSE(edit::trimStart(f.tl, id, 370, ctx()));

    // Stills/text are not limited by a source length.
    Clip img = videoClip(0, 10);
    img.kind = ClipKind::Image;
    const ClipId imgId = f.add(f.v2, img);
    CHECK(edit::trimEnd(f.tl, imgId, 100000, ctx()));
    CHECK(f.tl.findClip(imgId)->sourceIn == Time::zero());
}

TEST_CASE("split keeps content continuous and links the right halves", "[edit]")
{
    Fixture f;
    Clip v = videoClip(10, 90, 15);
    Clip a = v;
    a.id = Uuid::generate();
    a.kind = ClipKind::Audio;
    v.link = a.link = Uuid::generate();
    const ClipId vid = f.add(f.v1, v);
    f.add(f.a1, a);

    std::vector<ClipId> created;
    REQUIRE(edit::splitClips(f.tl, withLinkedClips(f.tl, {vid}), 40, ctx(), &created));
    REQUIRE(created.size() == 2);
    const Clip* left = f.tl.findClip(vid);
    const Clip* right = f.tl.findClip(created[0]);
    CHECK(left->start == 10);
    CHECK(left->duration == 30);
    CHECK(right->start == 40);
    CHECK(right->duration == 60);
    // Right half continues where the left stopped in the source.
    CHECK(right->sourceIn == *frameToTime(15 + 30, kRate));
    // Right halves are linked to each other, but not to the left halves.
    const Clip* rightAudio = f.tl.findClip(created[1]);
    REQUIRE(right->link);
    CHECK(right->link == rightAudio->link);
    CHECK(right->link != left->link);

    // Splitting at an edge or outside does nothing (and reports it).
    CHECK_FALSE(edit::splitClips(f.tl, {vid}, 10, ctx()));
    CHECK_FALSE(edit::splitClips(f.tl, {vid}, 40, ctx()));
    CHECK(f.tl.clipCount() == 4);
    CHECK(validateTimeline(f.tl));
}

TEST_CASE("delete unlinks orphaned partners", "[edit]")
{
    Fixture f;
    Clip v = videoClip(0, 30);
    Clip a = v;
    a.id = Uuid::generate();
    a.kind = ClipKind::Audio;
    v.link = a.link = Uuid::generate();
    const ClipId vid = f.add(f.v1, v);
    const ClipId aid = f.add(f.a1, a);
    REQUIRE(edit::deleteClips(f.tl, {vid}));
    CHECK_FALSE(f.tl.findClip(vid));
    CHECK_FALSE(f.tl.findClip(aid)->link);
    CHECK_FALSE(edit::deleteClips(f.tl, {vid}));
}

TEST_CASE("copy and paste create independent copies", "[edit]")
{
    Fixture f;
    const ClipId x = f.add(f.v1, videoClip(10, 20));
    const ClipId y = f.add(f.v2, videoClip(15, 20));
    const auto clipboard = copyClips(f.tl, {y, x});
    REQUIRE(clipboard.size() == 2);
    CHECK(clipboard[0].clip.id == x); // ordered by start

    std::vector<ClipId> created;
    REQUIRE(edit::pasteClips(f.tl, clipboard, 100, ctx(), &created));
    REQUIRE(created.size() == 2);
    CHECK(f.tl.findClip(created[0])->start == 100);
    CHECK(f.tl.findClip(created[1])->start == 105); // relative offset kept
    CHECK(created[0] != x);

    // Pasting on top of existing clips fails without changing anything.
    const Timeline before = f.tl;
    CHECK_FALSE(edit::pasteClips(f.tl, clipboard, 100, ctx()));
    CHECK(f.tl == before);
}

TEST_CASE("track operations", "[edit]")
{
    Fixture f;
    TrackId added;
    REQUIRE(edit::addTrack(f.tl, TrackKind::Video, 1, "映像 3", &added));
    CHECK(f.tl.tracks[1].id == added);
    CHECK(edit::renameTrack(f.tl, added, "テロップ"));
    CHECK(f.tl.findTrack(added)->name == "テロップ");
    CHECK_FALSE(edit::renameTrack(f.tl, added, ""));
    CHECK(edit::setTrackVisible(f.tl, added, false));
    CHECK(edit::setTrackMuted(f.tl, f.a1, true));
    CHECK(edit::removeTrack(f.tl, added));
    CHECK(edit::removeTrack(f.tl, f.a2));
    CHECK_FALSE(edit::removeTrack(f.tl, f.a1)); // last audio track stays
    CHECK(f.tl.tracks.size() == 3);
}

TEST_CASE("snapping", "[edit]")
{
    Fixture f;
    const ClipId a = f.add(f.v1, videoClip(30, 30)); // edges 30, 60
    const ClipId b = f.add(f.v2, videoClip(100, 10)); // edges 100, 110
    const auto pts = snapPoints(f.tl, {b}, 75);
    CHECK(pts == std::vector<std::int64_t>{0, 30, 60, 75});
    CHECK(snapFrame(57, pts, 5) == 60);
    CHECK(snapFrame(52, pts, 5) == 52);
    CHECK(snapFrame(77, pts, 5) == 75);
    CHECK(snapFrame(-3, pts, 5) == 0);
    (void)a;
}

TEST_CASE("clips for assets and frame counts", "[edit]")
{
    CHECK(framesForDuration(*Time::fromSeconds(2), FrameRate::fps30()) == 60);
    // 2.002 s of 29.97 material = 60 frames exactly; a hair more needs a 61st frame.
    const Time t = *frameToTime(60, FrameRate::fps29_97());
    CHECK(framesForDuration(t, FrameRate::fps29_97()) == 60);
    CHECK(framesForDuration(Time::fromTicks(t.ticks() + 1), FrameRate::fps29_97()) == 61);
    CHECK(framesForDuration(Time::zero(), FrameRate::fps30()) == 1);

    MediaAsset asset;
    asset.id = Uuid::generate();
    asset.path = "clip.mp4";
    CHECK_FALSE(makeClipForAsset(asset, ClipKind::Video, 0, kRate, 150)); // not analysed yet
    asset.status = AssetStatus::Ready;
    asset.info = MediaInfo{};
    asset.info->duration = *Time::fromSeconds(3);
    const auto clip = makeClipForAsset(asset, ClipKind::Video, 12, kRate, 150);
    REQUIRE(clip);
    CHECK(clip->start == 12);
    CHECK(clip->duration == 90);
    CHECK(clip->asset == asset.id);
    CHECK(clip->name == "clip.mp4");
    const auto still = makeClipForAsset(asset, ClipKind::Image, 0, kRate, 150);
    CHECK(still->duration == 150);
}

TEST_CASE("object properties are validated", "[edit]")
{
    Fixture f;
    const ClipId v = f.add(f.v1, videoClip(0, 60));
    Transform t;
    t.x = 100;
    t.y = -50;
    t.scaleX = 2.0;
    t.rotation = 45;
    t.opacity = 0.5;
    REQUIRE(edit::setTransform(f.tl, v, t));
    CHECK(f.tl.findClip(v)->transform == t);
    t.scaleX = 0;
    CHECK_FALSE(edit::setTransform(f.tl, v, t));
    t.scaleX = 1;
    t.opacity = 1.5;
    CHECK_FALSE(edit::setTransform(f.tl, v, t));
    t.opacity = 1;
    t.x = std::nan("");
    CHECK_FALSE(edit::setTransform(f.tl, v, t));

    CHECK(edit::setFade(f.tl, v, Fade{20, 40}));
    CHECK_FALSE(edit::setFade(f.tl, v, Fade{30, 31})); // longer than the clip
    CHECK_FALSE(edit::setFade(f.tl, v, Fade{-1, 0}));
    CHECK_FALSE(edit::setText(f.tl, v, "x", TextStyle{})); // not a text clip
    CHECK_FALSE(edit::setVolume(f.tl, v, 1.0));            // not an audio clip

    Clip a = videoClip(0, 30);
    a.kind = ClipKind::Audio;
    const ClipId aid = f.add(f.a1, a);
    CHECK(edit::setVolume(f.tl, aid, 0.5));
    CHECK_FALSE(edit::setVolume(f.tl, aid, 5.0));
    Transform audioT;
    CHECK_FALSE(edit::setTransform(f.tl, aid, audioT));

    REQUIRE(edit::setTrackLocked(f.tl, f.v1, true));
    CHECK_FALSE(edit::setFade(f.tl, v, Fade{}));
    CHECK_FALSE(edit::setClipEnabled(f.tl, v, false));
}

TEST_CASE("fades follow trims and splits", "[edit]")
{
    Fixture f;
    const ClipId id = f.add(f.v1, videoClip(0, 100));
    REQUIRE(edit::setFade(f.tl, id, Fade{30, 40}));
    CHECK(fadeFactor(*f.tl.findClip(id), 0) == 0.0);
    CHECK(fadeFactor(*f.tl.findClip(id), 15) == 0.5);
    CHECK(fadeFactor(*f.tl.findClip(id), 50) == 1.0);
    CHECK(fadeFactor(*f.tl.findClip(id), 99) == 0.0);

    // Trimming to 50 frames shrinks the fade-out so both still fit.
    REQUIRE(edit::trimEnd(f.tl, id, 50, ctx()));
    CHECK(f.tl.findClip(id)->fade == Fade{30, 20});

    std::vector<ClipId> created;
    REQUIRE(edit::splitClips(f.tl, {id}, 25, ctx(), &created));
    CHECK(f.tl.findClip(id)->fade == Fade{25, 0});           // left keeps the fade-in (clamped)
    CHECK(f.tl.findClip(created[0])->fade == Fade{0, 20});   // right keeps the fade-out
    CHECK(validateTimeline(f.tl));
}
