#include "destiny/model/MediaLibrary.h"
#include "destiny/model/PathUtil.h"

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
        path = fs::temp_directory_path() / ("destiny_test_" + std::to_string(rd()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path touch(const std::string& name) const
    {
        const fs::path p = path / name;
        std::ofstream(p) << "x";
        return p;
    }
};

struct RecordingObserver final : MediaLibraryObserver {
    std::vector<std::string> events;
    void assetAboutToBeAdded(std::size_t) override {}
    void assetAdded(const AssetId&, std::size_t i) override { events.push_back("add " + std::to_string(i)); }
    void assetChanged(const AssetId&, std::size_t i) override { events.push_back("change " + std::to_string(i)); }
    void assetAboutToBeRemoved(const AssetId&, std::size_t i) override
    {
        events.push_back("removing " + std::to_string(i));
    }
    void assetRemoved(const AssetId&) override { events.push_back("removed"); }
    void libraryAboutToReset() override { events.push_back("resetting"); }
    void libraryReset() override { events.push_back("reset"); }
};

MediaInfo someInfo()
{
    MediaInfo info;
    info.kind = MediaKind::Audio;
    info.audio = AudioStreamInfo{};
    return info;
}

} // namespace

TEST_CASE("paths are compared after normalization", "[library]")
{
    CHECK(samePath("a/b/../c.mp4", "a/c.mp4"));
    CHECK(samePath("./a.mp4", "a.mp4"));
    CHECK_FALSE(samePath("a.mp4", "b.mp4"));
}

TEST_CASE("add, duplicate detection and probe results", "[library]")
{
    TempDir dir;
    MediaLibrary lib;
    RecordingObserver obs;
    lib.addObserver(&obs);

    const auto a = lib.add(dir.touch("a.wav"));
    CHECK(a.inserted);
    const auto again = lib.add(dir.path / "x" / ".." / "a.wav");
    CHECK_FALSE(again.inserted);
    CHECK(again.id == a.id);
    CHECK(lib.size() == 1);

    const MediaAsset* asset = lib.find(a.id);
    REQUIRE(asset);
    CHECK(asset->status == AssetStatus::Analyzing);
    CHECK(asset->displayName() == "a.wav");

    CHECK(lib.setProbeSucceeded(a.id, asset->revision, someInfo()));
    CHECK(lib.find(a.id)->status == AssetStatus::Ready);
    CHECK(lib.find(a.id)->info);

    CHECK(obs.events == std::vector<std::string>{"add 0", "change 0"});
    lib.removeObserver(&obs);
}

TEST_CASE("stale probe results are ignored", "[library]")
{
    TempDir dir;
    MediaLibrary lib;
    const auto a = lib.add(dir.touch("a.wav"));
    const auto oldRevision = lib.find(a.id)->revision;
    REQUIRE(lib.relink(a.id, dir.touch("b.wav")));
    CHECK(lib.find(a.id)->revision != oldRevision);

    // A probe started before the relink finishes late: must not apply.
    CHECK_FALSE(lib.setProbeSucceeded(a.id, oldRevision, someInfo()));
    CHECK(lib.find(a.id)->status == AssetStatus::Analyzing);
    CHECK_FALSE(lib.setProbeFailed(Uuid::generate(), 1, "x"));
}

TEST_CASE("probe failure distinguishes broken from missing files", "[library]")
{
    TempDir dir;
    MediaLibrary lib;
    const auto present = lib.add(dir.touch("broken.mp4"));
    const auto gone = lib.add(dir.path / "gone.mp4");
    lib.setProbeFailed(present.id, lib.find(present.id)->revision, "invalid data");
    lib.setProbeFailed(gone.id, lib.find(gone.id)->revision, "no such file");
    CHECK(lib.find(present.id)->status == AssetStatus::Error);
    CHECK(lib.find(present.id)->error == "invalid data");
    CHECK(lib.find(gone.id)->status == AssetStatus::Missing);
}

TEST_CASE("link status refresh and relink keep the asset id", "[library]")
{
    TempDir dir;
    MediaLibrary lib;
    const fs::path original = dir.touch("clip.wav");
    const auto a = lib.add(original);
    lib.setProbeSucceeded(a.id, lib.find(a.id)->revision, someInfo());

    CHECK(lib.refreshLinkStatus().empty());

    fs::remove(original);
    CHECK(lib.refreshLinkStatus() == std::vector<AssetId>{a.id});
    CHECK(lib.find(a.id)->status == AssetStatus::Missing);
    CHECK(lib.find(a.id)->info); // metadata is kept while missing

    // File comes back at the same place -> Ready again without re-probe.
    dir.touch("clip.wav");
    lib.refreshLinkStatus();
    CHECK(lib.find(a.id)->status == AssetStatus::Ready);

    // Relink to a moved file.
    fs::remove(original);
    lib.refreshLinkStatus();
    const fs::path moved = dir.touch("moved.wav");
    REQUIRE(lib.relink(a.id, moved));
    CHECK(lib.find(a.id)->id == a.id);
    CHECK(samePath(lib.find(a.id)->path, moved));
    CHECK(lib.find(a.id)->status == AssetStatus::Analyzing);

    // Cannot relink onto a file that another asset already uses.
    const auto b = lib.add(dir.touch("other.wav"));
    CHECK_FALSE(lib.relink(b.id, moved));
    CHECK(lib.relink(a.id, moved)); // relinking to its own path is fine
}

TEST_CASE("remove notifies before and after", "[library]")
{
    TempDir dir;
    MediaLibrary lib;
    const auto a = lib.add(dir.touch("a.wav"));
    const auto b = lib.add(dir.touch("b.wav"));
    RecordingObserver obs;
    lib.addObserver(&obs);
    CHECK(lib.remove(a.id));
    CHECK_FALSE(lib.remove(a.id));
    CHECK(obs.events == std::vector<std::string>{"removing 0", "removed"});
    CHECK(lib.indexOf(b.id) == 0u);
    lib.removeObserver(&obs);
}
