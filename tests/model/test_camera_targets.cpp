// Camera phase 4: target layers — which camera films which objects.

#include "destiny/model/CameraTargets.h"
#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::model;

namespace {

/// Timeline with `video` video tracks and one audio track between the
/// second and third video track (audio tracks do not count as layers).
Timeline makeTimeline(int video)
{
    Timeline tl;
    for (int i = 0; i < video; ++i) {
        Track t;
        t.id = Uuid::generate();
        t.kind = TrackKind::Video;
        t.name = "V" + std::to_string(i + 1);
        tl.tracks.push_back(t);
        if (i == 1) {
            Track a;
            a.id = Uuid::generate();
            a.kind = TrackKind::Audio;
            a.name = "A";
            tl.tracks.push_back(a);
        }
    }
    return tl;
}

/// Index into tl.tracks of layer `n` (1-based).
std::size_t trackOfLayer(const Timeline& tl, int n)
{
    const auto layers = layerNumbers(tl);
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (layers[i] == n) {
            return i;
        }
    }
    FAIL("no such layer");
    return 0;
}

Clip object(RenderMode mode = RenderMode::Extended, std::int64_t start = 0, std::int64_t duration = 100)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = "x";
    c.start = start;
    c.duration = duration;
    c.renderMode = mode;
    return c;
}

Clip camera(int targetLayers = 0, std::int64_t start = 0, std::int64_t duration = 100)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Camera;
    c.start = start;
    c.duration = duration;
    c.camera.targetLayers = targetLayers;
    return c;
}

Clip put(Timeline& tl, int layer, Clip c)
{
    auto& clips = tl.tracks[trackOfLayer(tl, layer)].clips;
    clips.push_back(std::move(c));
    return clips.back();
}

} // namespace

TEST_CASE("layers are the video tracks counted from the top", "[camera][camera-targets]")
{
    const Timeline tl = makeTimeline(4);
    CHECK(layerNumbers(tl) == std::vector<int>{1, 2, 0, 3, 4});
    CHECK_FALSE(cameraAt(tl, 0).camera);
}

TEST_CASE("target range: the layers below the camera, limited by the target layer count", "[camera][camera-targets]")
{
    Timeline tl = makeTimeline(6);
    const ClipId cam = put(tl, 2, camera(0)).id;

    CameraAssignment a = cameraAt(tl, 10);
    REQUIRE(a.camera == cam);
    CHECK(a.cameraLayer == 2);
    CHECK(a.firstLayer == 3);
    CHECK(a.lastLayer == 6); // 0 = all below

    tl.tracks[trackOfLayer(tl, 2)].clips[0].camera.targetLayers = 2;
    a = cameraAt(tl, 10);
    CHECK(a.firstLayer == 3);
    CHECK(a.lastLayer == 4);
    // More than there are: up to the last layer.
    tl.tracks[trackOfLayer(tl, 2)].clips[0].camera.targetLayers = 50;
    CHECK(cameraAt(tl, 10).lastLayer == 6);

    // A camera on the last layer films nothing.
    Timeline last = makeTimeline(3);
    put(last, 3, camera());
    const CameraAssignment b = cameraAt(last, 0);
    REQUIRE(b.camera);
    CHECK(b.lastLayer < b.firstLayer);

    // Outside the camera's time: no camera.
    CHECK_FALSE(cameraAt(tl, 100).camera);
    CHECK(cameraAt(tl, 99).camera == cam);
}

TEST_CASE("target objects: extended, in range, not excluded", "[camera][camera-targets]")
{
    Timeline tl = makeTimeline(6);
    const Clip above = put(tl, 1, object());
    put(tl, 2, camera(2)); // films layers 3 and 4
    const Clip inRange = put(tl, 3, object());
    const Clip standard = put(tl, 4, object(RenderMode::Standard));
    Clip ex = object();
    ex.cameraExcluded = true;
    const Clip excluded = put(tl, 5, ex);
    const Clip outside = put(tl, 6, object());

    const CameraAssignment a = cameraAt(tl, 0);
    auto state = [&](int layer, const Clip& c) { return cameraTargetOf(tl, a, trackOfLayer(tl, layer), c); };
    CHECK(state(1, above) == CameraTarget::AboveCamera);
    CHECK(state(3, inRange) == CameraTarget::Filmed);
    CHECK(state(4, standard) == CameraTarget::Standard);
    CHECK(state(5, excluded) == CameraTarget::Excluded);
    CHECK(state(6, outside) == CameraTarget::OutsideRange);
    CHECK(state(2, tl.tracks[trackOfLayer(tl, 2)].clips[0]) == CameraTarget::NotVisual);
    CHECK(filmedClips(tl, 0) == std::vector<ClipId>{inRange.id});

    // Widening the range to all below: layer 6 joins; the excluded one stays out.
    tl.tracks[trackOfLayer(tl, 2)].clips[0].camera.targetLayers = 0;
    CHECK(filmedClips(tl, 0) == std::vector<ClipId>{inRange.id, outside.id});
    // Without a camera nothing is filmed.
    CHECK(cameraTargetOf(tl, cameraAt(tl, 500), trackOfLayer(tl, 3), inRange) == CameraTarget::NoCamera);
}

TEST_CASE("hidden and disabled tracks and several cameras", "[camera][camera-targets]")
{
    Timeline tl = makeTimeline(5);
    const ClipId upper = put(tl, 1, camera(1)).id; // films layer 2
    const ClipId lower = put(tl, 3, camera()).id;
    const ClipId obj2 = put(tl, 2, object()).id;
    const ClipId obj4 = put(tl, 4, object()).id;

    // Only one camera is in charge: the upper one; the other is reported.
    CameraAssignment a = cameraAt(tl, 0);
    CHECK(a.camera == upper);
    CHECK(a.ignoredCameras == std::vector<ClipId>{lower});
    CHECK(filmedClips(tl, 0) == std::vector<ClipId>{obj2}); // layer 4 is outside the upper camera's range

    // Hiding the upper camera's track hands over to the lower camera.
    tl.tracks[trackOfLayer(tl, 1)].visible = false;
    a = cameraAt(tl, 0);
    CHECK(a.camera == lower);
    CHECK(a.ignoredCameras.empty());
    CHECK(filmedClips(tl, 0) == std::vector<ClipId>{obj4});
    // Disabling it as well: no camera.
    tl.tracks[trackOfLayer(tl, 3)].clips[0].enabled = false;
    CHECK_FALSE(cameraAt(tl, 0).camera);

    // A hidden layer still counts (numbers do not move), and its objects are not listed.
    tl.tracks[trackOfLayer(tl, 1)].visible = true;
    tl.tracks[trackOfLayer(tl, 1)].clips[0].camera.targetLayers = 3; // layers 2-4
    tl.tracks[trackOfLayer(tl, 2)].visible = false;
    a = cameraAt(tl, 0);
    CHECK(a.lastLayer == 4);
    CHECK(filmedClips(tl, 0) == std::vector<ClipId>{obj4});
}

TEST_CASE("excluding objects from the camera: edit and file", "[camera][camera-targets][serializer]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    Clip text = object();
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, text, {}));
    REQUIRE(edit::setCameraExcluded(tl, text.id, true));
    CHECK(tl.findClip(text.id)->cameraExcluded);
    Clip cam = camera();
    REQUIRE(edit::insertClip(tl, tl.tracks[1].id, cam, {}));
    CHECK_FALSE(edit::setCameraExcluded(tl, cam.id, true)); // cameras are not filmed

    const std::string json = serializeProject(p, {});
    CHECK(json.find("\"formatVersion\": 16") != std::string::npos);
    LoadResult r = parseProject(json, {});
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.findClip(text.id)->cameraExcluded);
    // Missing in a file: not excluded.
    std::string old = json;
    old.replace(old.find("\"cameraExcluded\": true"), 22, "\"oldExcluded\": true   ");
    r = parseProject(old, {});
    REQUIRE(r.data);
    CHECK_FALSE(r.data->scenes[0].timeline.findClip(text.id)->cameraExcluded);
}
