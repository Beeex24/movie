// Camera phase 3: the camera control object in the model.

#include "destiny/model/Animate.h"
#include <algorithm>
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace destiny;
using namespace destiny::model;

namespace {

ClipId addCamera(Project& p, std::size_t track = 0)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Camera;
    c.name = "カメラ制御";
    c.duration = 90;
    REQUIRE(edit::insertClip(p.mainScene().timeline, p.mainScene().timeline.tracks[track].id, c, {}));
    return c.id;
}

} // namespace

TEST_CASE("camera objects: kind, defaults and what they do not have", "[camera][camera-object]")
{
    CHECK_FALSE(isVisual(ClipKind::Camera));
    CHECK(isVisual(ClipKind::Text));
    CHECK_FALSE(isVisual(ClipKind::Audio));
    CHECK(trackKindFor(ClipKind::Camera) == TrackKind::Video);
    CHECK(std::string(toString(ClipKind::Camera)) == "camera");
    CHECK(clipKindFromString("camera") == ClipKind::Camera);

    // The defaults are the default camera.
    const CameraSettings d;
    CHECK(d.z == -1024.0);
    CHECK(d.focalLength == 1024.0);
    CHECK(d.zoom == 1.0);
    CHECK_FALSE(d.useTarget);
    CHECK(d.targetLayers == 0);
    CHECK(edit::checkCamera(d).empty());

    Project p;
    const ClipId id = addCamera(p);
    Timeline& tl = p.mainScene().timeline;
    // Not drawn: no placement, drawing mode or scene change; only camera values animate.
    CHECK_FALSE(edit::setTransform(tl, id, Transform{}));
    CHECK_FALSE(edit::setRenderMode(tl, id, RenderMode::Extended));
    for (const auto& v : animatableValues(*tl.findClip(id))) {
        CHECK(v.path.rfind("camera.", 0) == 0);
    }
    CHECK_FALSE(edit::setKeyframe(tl, id, param::kX, {0, 10.0}));
    // A camera cannot go on an audio track.
    Clip onAudio = *tl.findClip(id);
    onAudio.id = Uuid::generate();
    const auto audioTrack = std::find_if(tl.tracks.begin(), tl.tracks.end(),
                                         [](const Track& t) { return t.kind == TrackKind::Audio; });
    REQUIRE(audioTrack != tl.tracks.end());
    CHECK_FALSE(edit::insertClip(tl, audioTrack->id, onAudio, {}));
}

TEST_CASE("camera settings are validated and edited", "[camera][camera-object]")
{
    Project p;
    const ClipId id = addCamera(p);
    Timeline& tl = p.mainScene().timeline;
    CameraSettings c;
    c.x = 300;
    c.y = -200;
    c.z = -1500;
    c.rotationX = 10;
    c.rotationY = -25;
    c.rotationZ = 5;
    c.focalLength = 2000;
    c.zoom = 1.5;
    c.useTarget = true;
    c.targetX = 1;
    c.targetY = 2;
    c.targetZ = 3;
    c.targetLayers = 4;
    REQUIRE(edit::setCamera(tl, id, c));
    CHECK(tl.findClip(id)->camera == c);

    using Breaker = void (*)(CameraSettings&);
    const Breaker breakers[] = {[](CameraSettings& s) { s.focalLength = 0.5; }, [](CameraSettings& s) { s.zoom = 0.0; },
                                [](CameraSettings& s) { s.zoom = 101.0; },
                                [](CameraSettings& s) { s.x = std::numeric_limits<double>::infinity(); },
                                [](CameraSettings& s) { s.targetLayers = -1; },
                                [](CameraSettings& s) { s.targetZ = 2e6; }};
    for (Breaker broken : breakers) {
        CameraSettings bad = c;
        broken(bad);
        CHECK_FALSE(edit::checkCamera(bad).empty());
        CHECK_FALSE(edit::setCamera(tl, id, bad));
    }
    CHECK(tl.findClip(id)->camera == c); // unchanged by refused edits

    // Only camera objects have camera settings.
    Clip text;
    text.id = Uuid::generate();
    text.kind = ClipKind::Text;
    text.start = 200;
    text.duration = 10;
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, text, {}));
    CHECK_FALSE(edit::setCamera(tl, text.id, c));
    // Locked track.
    tl.tracks[0].locked = true;
    CameraSettings other = c;
    other.x = 0;
    CHECK_FALSE(edit::setCamera(tl, id, other));
}

TEST_CASE("camera objects round trip through the project file", "[camera][camera-object][serializer]")
{
    Project p;
    const ClipId id = addCamera(p);
    CameraSettings c;
    c.x = 12.5;
    c.z = -777;
    c.rotationY = 33;
    c.focalLength = 1500;
    c.zoom = 0.75;
    c.useTarget = true;
    c.targetX = -40;
    c.targetLayers = 2;
    REQUIRE(edit::setCamera(p.mainScene().timeline, id, c));
    p.mainScene().timeline.tracks[0].clips[0].enabled = false; // on/off is the clip's own switch

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 11") != std::string::npos);
    CHECK(json.find("\"kind\": \"camera\"") != std::string::npos);
    const LoadResult r = parseProject(json, {});
    INFO(r.error);
    REQUIRE(r.data);
    const Clip* loaded = r.data->scenes[0].timeline.findClip(id);
    REQUIRE(loaded);
    CHECK(loaded->kind == ClipKind::Camera);
    CHECK(loaded->camera == c);
    CHECK_FALSE(loaded->enabled);

    // Out-of-range settings in a file are refused with a message.
    std::string bad = json;
    bad.replace(bad.find("\"focalLength\": 1500.0"), 21, "\"focalLength\": 0.0000");
    const LoadResult refused = parseProject(bad, {});
    CHECK_FALSE(refused.data);
    CHECK(refused.error.find("カメラ") != std::string::npos);
}
