#include "destiny/model/ProjectSerializer.h"
#include "destiny/model/TimelineEdit.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <random>

using namespace destiny;
using namespace destiny::model;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir()
    {
        std::random_device rd;
        path = fs::temp_directory_path() / ("destiny_proj_" + std::to_string(rd()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void touch(const fs::path& p)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "media";
}

/// A project using most features: NTSC rate, assets with info, linked clips,
/// text, locked/hidden/muted tracks, non-ASCII names.
void buildSample(Project& p, const fs::path& mediaFile)
{
    p.settings.width = 1280;
    p.settings.height = 720;
    p.settings.frameRate = FrameRate::fps29_97();
    const auto added = p.assets().add(mediaFile);
    MediaInfo info;
    info.kind = MediaKind::Video;
    info.duration = *Time::fromSeconds(20);
    info.video = VideoStreamInfo{};
    info.video->codec = "h264";
    info.video->width = 1920;
    info.video->height = 1080;
    info.video->frameRate = FrameRate::fps29_97();
    info.video->rotationDegrees = 90;
    info.audio = AudioStreamInfo{};
    info.audio->sampleRate = 48000;
    info.audio->channels = 2;
    p.assets().setProbeSucceeded(added.id, p.assets().find(added.id)->revision, info);

    Timeline& tl = p.mainScene().timeline;
    EditContext ctx;
    ctx.frameRate = p.settings.frameRate;
    Clip v;
    v.id = Uuid::generate();
    v.kind = ClipKind::Video;
    v.name = "インタビュー";
    v.asset = added.id;
    v.start = 30;
    v.duration = 120;
    v.sourceIn = *frameToTime(15, p.settings.frameRate);
    Clip a = v;
    a.id = Uuid::generate();
    a.kind = ClipKind::Audio;
    v.link = a.link = Uuid::generate();
    REQUIRE(edit::insertClip(tl, tl.tracks[0].id, v, ctx));
    REQUIRE(edit::insertClip(tl, tl.tracks[2].id, a, ctx));
    Clip t;
    t.id = Uuid::generate();
    t.kind = ClipKind::Text;
    t.text = "こんにちは\n2行目";
    t.start = 0;
    t.duration = 90;
    REQUIRE(edit::insertClip(tl, tl.tracks[1].id, t, ctx));
    REQUIRE(edit::setTrackLocked(tl, tl.tracks[1].id, true));
    REQUIRE(edit::setTrackMuted(tl, tl.tracks[3].id, true));
    REQUIRE(edit::renameTrack(tl, tl.tracks[0].id, "メイン映像"));
}

} // namespace

TEST_CASE("save and load round trip preserves everything", "[serializer]")
{
    TempDir dir;
    const fs::path media = dir.path / "素材" / "clip.mp4";
    touch(media);
    const fs::path file = dir.path / "テスト.destiny";

    Project original;
    buildSample(original, media);
    REQUIRE(saveProjectFile(original, file).empty());
    CHECK_FALSE(fs::exists(fs::path(file) += ".saving"));

    const LoadResult loaded = loadProjectFile(file);
    INFO(loaded.error);
    REQUIRE(loaded.data);
    CHECK(loaded.warnings.empty());
    const ProjectData& d = *loaded.data;
    CHECK(d.settings == original.settings);
    REQUIRE(d.scenes.size() == 1);
    CHECK(d.scenes[0].id == original.mainScene().id);
    CHECK(d.scenes[0].timeline == original.mainScene().timeline);

    REQUIRE(d.assets.size() == 1);
    const MediaAsset& a = d.assets[0];
    CHECK(a.id == original.assets().assets()[0].id);
    CHECK(a.status == AssetStatus::Analyzing); // file exists -> will be re-analysed
    REQUIRE(a.info);
    CHECK(a.info->duration == *Time::fromSeconds(20));
    CHECK(a.info->video->frameRate == FrameRate::fps29_97());
    CHECK(a.info->video->rotationDegrees == 90);
    CHECK(a.info->audio->channels == 2);

    // Loading into a Project and saving again gives byte-identical output.
    Project reloaded;
    reloaded.assign(*loaded.data);
    CHECK(serializeProject(reloaded, file) == serializeProject(original, file));
}

TEST_CASE("moved project folders find media via relative paths", "[serializer]")
{
    TempDir dir;
    const fs::path oldRoot = dir.path / "old";
    const fs::path media = oldRoot / "media" / "a.mp4";
    touch(media);
    Project p;
    buildSample(p, media);
    REQUIRE(saveProjectFile(p, oldRoot / "p.destiny").empty());

    fs::rename(oldRoot, dir.path / "new");
    const LoadResult r = loadProjectFile(dir.path / "new" / "p.destiny");
    REQUIRE(r.data);
    CHECK(r.data->assets[0].status == AssetStatus::Analyzing);
    CHECK(r.data->assets[0].path.filename() == "a.mp4");
    CHECK(r.data->assets[0].path.parent_path().parent_path().filename() == "new");
    CHECK(r.warnings.size() == 1);

    // Media really gone -> Missing, but the project still opens with its info.
    fs::remove(dir.path / "new" / "media" / "a.mp4");
    const LoadResult missing = loadProjectFile(dir.path / "new" / "p.destiny");
    REQUIRE(missing.data);
    CHECK(missing.data->assets[0].status == AssetStatus::Missing);
    CHECK(missing.data->assets[0].info);
}

TEST_CASE("invalid and incompatible files are rejected with a message", "[serializer]")
{
    CHECK_FALSE(parseProject("not json", {}).data);
    CHECK_FALSE(parseProject("{}", {}).data);
    CHECK_FALSE(parseProject(R"({"format":"something-else","formatVersion":1})", {}).data);

    Project p;
    const std::string good = serializeProject(p, {});
    REQUIRE(parseProject(good, {}).data);

    std::string newer = good;
    newer.replace(newer.find("\"formatVersion\": 17"), 19, "\"formatVersion\": 99");
    const LoadResult r = parseProject(newer, {});
    CHECK_FALSE(r.data);
    CHECK(r.error.find("新しいバージョン") != std::string::npos);

    std::string older = good;
    older.replace(older.find("\"formatVersion\": 17"), 19, "\"formatVersion\": 0");
    CHECK_FALSE(parseProject(older, {}).data);

    // Overlapping clips (hand-edited file) are refused instead of loaded broken.
    Project q;
    Timeline& tl = q.mainScene().timeline;
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.duration = 10;
    tl.tracks[0].clips.push_back(c);
    c.id = Uuid::generate();
    c.start = 5;
    tl.tracks[0].clips.push_back(c);
    const LoadResult broken = parseProject(serializeProject(q, {}), {});
    CHECK_FALSE(broken.data);
    CHECK(broken.error.find("重なり") != std::string::npos);
}

TEST_CASE("clips referencing unknown assets are dropped with a warning", "[serializer]")
{
    Project p;
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Image;
    c.asset = Uuid::generate(); // no such asset
    c.duration = 10;
    p.mainScene().timeline.tracks[0].clips.push_back(c);
    const LoadResult r = parseProject(serializeProject(p, {}), {});
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.clipCount() == 0);
    CHECK(r.warnings.size() == 1);
}

TEST_CASE("asset usage check", "[serializer]")
{
    TempDir dir;
    const fs::path media = dir.path / "a.mp4";
    touch(media);
    Project p;
    buildSample(p, media);
    const AssetId id = p.assets().assets()[0].id;
    CHECK(isAssetUsed(p, id));
    CHECK_FALSE(isAssetUsed(p, Uuid::generate()));
}

TEST_CASE("version 1 files are migrated to the current format", "[serializer]")
{
    // A file as written by version 0.3.0 (formatVersion 1): no transform,
    // fade, volume or text style; text was drawn at 7% of the height.
    const std::string v1 = R"({
      "format": "destiny-project", "formatVersion": 1,
      "settings": {"width": 1280, "height": 720, "frameRate": {"num": 30, "den": 1}, "sampleRate": 48000},
      "assets": [],
      "scenes": [{"id": "6b1e7f3a-1c2d-4e5f-8a9b-0c1d2e3f4a5b", "name": "メイン", "tracks": [
        {"id": "7c2f8a4b-2d3e-4f60-9bac-1d2e3f4a5b6c", "kind": "video", "name": "映像 1",
         "locked": false, "visible": true, "muted": false, "clips": [
          {"id": "8d3a9b5c-3e4f-4071-8cbd-2e3f4a5b6c7d", "kind": "text", "name": "テキスト", "asset": null,
           "start": 0, "duration": 90, "sourceIn": 0, "link": null, "enabled": true, "text": "旧形式"}]}]}]
    })";
    const LoadResult r = parseProject(v1, {});
    INFO(r.error);
    REQUIRE(r.data);
    const Clip& c = r.data->scenes[0].timeline.tracks[0].clips[0];
    CHECK(c.text == "旧形式");
    CHECK(c.textStyle.fontSize == 50.0); // 7% of 720
    CHECK(c.transform == Transform{});
    CHECK(c.fade == Fade{});
    CHECK(c.volume == 1.0);
}

TEST_CASE("object properties round trip", "[serializer]")
{
    Project p;
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.text = "ABC";
    c.duration = 60;
    c.transform = Transform{120.5, -40.25, 1.5, 0.75, -12.5, 0.6};
    c.fade = Fade{10, 20};
    c.textStyle.fontFamily = "Meiryo";
    c.textStyle.color = 0x80FF0000;
    c.textStyle.align = TextAlign::Right;
    c.textStyle.shadow = true;
    c.textStyle.background = true;
    c.textStyle.letterSpacing = -2.0;
    p.mainScene().timeline.tracks[0].clips.push_back(c);
    const LoadResult r = parseProject(serializeProject(p, {}), {});
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.tracks[0].clips[0] == c);

    const std::string bad = [&] {
        std::string s = serializeProject(p, {});
        s.replace(s.find("#80FF0000"), 9, "#80FF00ZZ");
        return s;
    }();
    CHECK_FALSE(parseProject(bad, {}).data);
}

TEST_CASE("track volume round trips and v2 files get the default", "[serializer]")
{
    Project p;
    Timeline& tl = p.mainScene().timeline;
    REQUIRE(edit::setTrackVolume(tl, tl.tracks[2].id, 0.25));
    CHECK_FALSE(edit::setTrackVolume(tl, tl.tracks[0].id, 0.5)); // video track
    CHECK_FALSE(edit::setTrackVolume(tl, tl.tracks[2].id, 5.0));
    const LoadResult r = parseProject(serializeProject(p, {}), {});
    REQUIRE(r.data);
    CHECK(r.data->scenes[0].timeline.tracks[2].volume == 0.25);

    // A v2 document without track volumes.
    std::string v2 = serializeProject(p, {});
    v2.replace(v2.find("\"formatVersion\": 17"), 19, "\"formatVersion\": 2");
    // Keys are sorted, so "volume" is the track's last key: rename it to
    // simulate a v2 file without track volumes.
    const auto pos = v2.find("\"volume\": 0.25");
    REQUIRE(pos != std::string::npos);
    v2.replace(pos, 9, "\"unused\":");
    const LoadResult old = parseProject(v2, {});
    INFO(old.error);
    REQUIRE(old.data);
    CHECK(old.data->scenes[0].timeline.tracks[2].volume == 1.0);
}

TEST_CASE("files from the Kumiki era still open", "[serializer]")
{
    CHECK(isProjectFileName("a.destiny"));
    CHECK(isProjectFileName("C:/作品/A.KUMIKI"));
    CHECK(isProjectFileName("p.Destiny"));
    CHECK_FALSE(isProjectFileName("clip.mp4"));
    CHECK_FALSE(isProjectFileName("destiny"));

    Project p;
    std::string text = serializeProject(p, {});
    const auto pos = text.find("destiny-project");
    REQUIRE(pos != std::string::npos);
    text.replace(pos, std::string("destiny-project").size(), "kumiki-project");
    const LoadResult r = parseProject(text, "old.kumiki");
    INFO(r.error);
    REQUIRE(r.data);
    CHECK_FALSE(parseProject(R"({"format":"other","formatVersion":3})", "x.destiny").data);
}
