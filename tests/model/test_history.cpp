#include "destiny/model/History.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::model;

namespace {

/// Performs an edit the way the application does: compute on a copy, then
/// record a snapshot command.
template <typename Fn>
bool perform(Project& p, History& h, const std::string& label, Fn&& fn, std::string mergeKey = {})
{
    Timeline next = p.mainScene().timeline;
    if (!fn(next)) {
        return false;
    }
    h.execute(std::make_unique<TimelineChangeCommand>(label, p.mainScene().id, p.mainScene().timeline, next,
                                                      std::move(mergeKey)),
              p);
    return true;
}

Clip clipAt(std::int64_t start)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Image;
    c.start = start;
    c.duration = 10;
    return c;
}

} // namespace

TEST_CASE("undo and redo restore exact timeline states", "[history]")
{
    Project p;
    History h;
    const TrackId v1 = p.mainScene().timeline.tracks[0].id;
    const Timeline s0 = p.mainScene().timeline;

    REQUIRE(perform(p, h, "追加", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(0), {}).ok; }));
    const Timeline s1 = p.mainScene().timeline;
    const ClipId id = s1.tracks[0].clips[0].id;
    REQUIRE(perform(p, h, "移動", [&](Timeline& t) { return edit::moveClips(t, {id}, 5, 0, TrackKind::Video).ok; }));
    const Timeline s2 = p.mainScene().timeline;

    CHECK(h.undoLabel() == "移動");
    REQUIRE(h.undo(p));
    CHECK(p.mainScene().timeline == s1);
    REQUIRE(h.undo(p));
    CHECK(p.mainScene().timeline == s0);
    CHECK_FALSE(h.undo(p));
    CHECK(h.redoLabel() == "追加");
    REQUIRE(h.redo(p));
    REQUIRE(h.redo(p));
    CHECK(p.mainScene().timeline == s2);
    CHECK_FALSE(h.redo(p));

    // A new edit after undo discards the redo branch.
    h.undo(p);
    REQUIRE(perform(p, h, "削除", [&](Timeline& t) { return edit::deleteClips(t, {id}).ok; }));
    CHECK_FALSE(h.canRedo());
    CHECK(h.undoLabel() == "削除");
}

TEST_CASE("clean state tracks saving", "[history]")
{
    Project p;
    History h;
    const TrackId v1 = p.mainScene().timeline.tracks[0].id;
    CHECK(h.isClean());
    perform(p, h, "a", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(0), {}).ok; });
    CHECK_FALSE(h.isClean());
    h.markClean();
    CHECK(h.isClean());
    perform(p, h, "b", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(20), {}).ok; });
    CHECK_FALSE(h.isClean());
    h.undo(p);
    CHECK(h.isClean()); // back at the saved state
    h.undo(p);
    CHECK_FALSE(h.isClean());
    // Branching away from the saved state makes it unreachable.
    perform(p, h, "c", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(40), {}).ok; });
    CHECK_FALSE(h.isClean());
    h.undo(p);
    CHECK_FALSE(h.isClean());
}

TEST_CASE("merge keys combine repeated edits into one step", "[history]")
{
    Project p;
    History h;
    const TrackId v1 = p.mainScene().timeline.tracks[0].id;
    perform(p, h, "追加", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(0), {}).ok; });
    const ClipId id = p.mainScene().timeline.tracks[0].clips[0].id;
    for (int i = 0; i < 5; ++i) {
        perform(p, h, "ナッジ", [&](Timeline& t) { return edit::moveClips(t, {id}, 1, 0, TrackKind::Video).ok; },
                "nudge");
    }
    CHECK(h.size() == 2);
    CHECK(p.mainScene().timeline.findClip(id)->start == 5);
    h.undo(p);
    CHECK(p.mainScene().timeline.findClip(id)->start == 0);
}

TEST_CASE("history limit drops the oldest steps", "[history]")
{
    Project p;
    History h(3);
    const TrackId v1 = p.mainScene().timeline.tracks[0].id;
    for (int i = 0; i < 5; ++i) {
        perform(p, h, "add", [&](Timeline& t) { return edit::insertClip(t, v1, clipAt(i * 20), {}).ok; });
    }
    CHECK(h.size() == 3);
    int undos = 0;
    while (h.undo(p)) {
        ++undos;
    }
    CHECK(undos == 3);
    CHECK(p.mainScene().timeline.clipCount() == 2);
    CHECK_FALSE(h.isClean()); // the empty saved state fell off the history
}
