#include "destiny/model/Backup.h"
#include "destiny/model/History.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <random>

using namespace destiny::model;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir()
    {
        std::mt19937_64 rng(std::random_device{}());
        path = fs::temp_directory_path() / ("destiny_backup_" + std::to_string(rng()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write(const fs::path& p, const std::string& text)
{
    std::ofstream(p, std::ios::binary) << text;
}

std::string read(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

} // namespace

TEST_CASE("backups keep the newest generations", "[backup]")
{
    TempDir dir;
    const fs::path project = dir.path / u8"作品.destiny";
    const fs::path folder = backupFolderFor(project);
    CHECK(folder.filename() == fs::path(u8"作品_backup"));

    // Nothing to back up before the first save.
    CHECK(backupBeforeSave(project, folder, 3, std::chrono::system_clock::now()).empty());
    CHECK(listBackups(project, folder).empty());

    auto t = std::chrono::system_clock::now();
    for (int i = 0; i < 5; ++i) {
        write(project, "version " + std::to_string(i));
        REQUIRE(backupBeforeSave(project, folder, 3, t + std::chrono::seconds(i)).empty());
    }
    const auto backups = listBackups(project, folder);
    REQUIRE(backups.size() == 3);
    CHECK(read(backups[0]) == "version 4"); // newest first
    CHECK(read(backups[2]) == "version 2");

    // Same second twice: both kept, and the later one counts as newer.
    write(project, "same second");
    REQUIRE(backupBeforeSave(project, folder, 10, t + std::chrono::seconds(4)).empty());
    write(project, "same second again");
    REQUIRE(backupBeforeSave(project, folder, 10, t + std::chrono::seconds(4)).empty());
    const auto same = listBackups(project, folder);
    REQUIRE(same.size() == 5);
    CHECK(read(same[0]) == "same second again");
    CHECK(read(same[1]) == "same second");

    // Other files in the folder are never touched.
    write(folder / "memo.txt", "x");
    write(folder / u8"別の作品_20260101-000000.destiny", "x");
    REQUIRE(backupBeforeSave(project, folder, 1, t + std::chrono::seconds(9)).empty());
    CHECK(listBackups(project, folder).size() == 1);
    CHECK(fs::exists(folder / "memo.txt"));
    CHECK(fs::exists(folder / u8"別の作品_20260101-000000.destiny"));

    // Disabled.
    CHECK(backupBeforeSave(project, folder, 0, t + std::chrono::seconds(20)).empty());
    CHECK(listBackups(project, folder).size() == 1);
}

TEST_CASE("backup name format", "[backup]")
{
    const std::string name = backupFileName("C:/x/demo.destiny", std::chrono::system_clock::now());
    REQUIRE(name.size() == std::string("demo_YYYYMMDD-HHMMSS.destiny").size());
    CHECK(name.rfind("demo_", 0) == 0);
    CHECK(name.substr(13, 1) == "-");
}

TEST_CASE("history can be marked dirty", "[backup]")
{
    History h;
    CHECK(h.isClean());
    h.markDirty();
    CHECK_FALSE(h.isClean());
    h.markClean();
    CHECK(h.isClean());
}
