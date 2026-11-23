#include "../media/TestMedia.h"

#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "media/MediaFormatting.h"
#include "media/MediaImportController.h"
#include "media/MediaLibraryModel.h"
#include "media/Paths.h"
#include "media/ThumbnailCache.h"
#include "panels/MediaPanel.h"

#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QListView>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <catch2/catch_test_macros.hpp>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

QString media(const char* name)
{
    return toQString(mediaPath(name));
}

/// Processes events until the importer is idle (or the timeout expires).
bool waitForImports(MediaImportController& importer, int timeoutMs = 30000)
{
    QElapsedTimer timer;
    timer.start();
    while (importer.pendingJobs() > 0 && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QApplication::processEvents();
    return importer.pendingJobs() == 0;
}

const model::MediaAsset* assetByName(model::MediaLibrary& lib, const QString& fileName)
{
    for (const auto& a : lib.assets()) {
        if (fromUtf8(a.displayName()) == fileName) {
            return &a;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("formatting helpers", "[media-ui]")
{
    CHECK(formatDuration(*Time::fromSeconds(5)) == "0:05");
    CHECK(formatDuration(*Time::fromSeconds(754)) == "12:34");
    CHECK(formatDuration(*Time::fromSeconds(3723)) == "1:02:03");
    CHECK(formatFileSize(512) == "512 B");
    CHECK(formatFileSize(1536) == "1.50 KB");
    CHECK(formatFileSize(5ull * 1024 * 1024 * 1024) == "5.00 GB");
    CHECK(formatFrameRate(FrameRate::fps29_97()) == "29.97 fps");
    CHECK(formatFrameRate(FrameRate::fps23_976()) == "23.976 fps");
    CHECK(formatFrameRate(FrameRate::fps60()) == "60 fps");

    MediaInfo audio;
    audio.kind = MediaKind::Audio;
    audio.audio = AudioStreamInfo{};
    audio.audio->sampleRate = 44100;
    audio.audio->channels = 2;
    CHECK(formatSummary(audio) == QStringLiteral("44.1 kHz · ステレオ"));
}

TEST_CASE("import dialog filter lists every supported extension", "[media-ui]")
{
    const QString filter = MediaPanel::importFileFilter();
    for (const char* ext : {"*.mp4", "*.mov", "*.mkv", "*.avi", "*.wav", "*.mp3", "*.aac", "*.flac", "*.png",
                            "*.jpg", "*.jpeg", "*.webp"}) {
        INFO(ext);
        CHECK(filter.contains(QLatin1String(ext)));
    }
}

TEST_CASE("asynchronous import: probe, thumbnails, errors, duplicates", "[media-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    AppSession session;
    auto& importer = session.importer();
    auto& lib = session.library();
    auto& model = session.libraryModel();

    QTemporaryDir tmp;
    const QString notMedia = tmp.filePath(QStringLiteral("notes.txt"));
    QFile(notMedia).open(QIODevice::WriteOnly);

    const auto summary = importer.importPaths(
        {media("video_ntsc.mp4"), media("image.png"), media("audio.flac"), media("broken.mp4"),
         media("日本語の素材.wav"), notMedia, tmp.filePath(QStringLiteral("missing.mp4"))});
    CHECK(summary.queued == 5);
    CHECK(summary.unsupported == QStringList{QStringLiteral("notes.txt")});
    CHECK(summary.notFound.size() == 1);

    // Rows appear immediately, in "analyzing" state, before any decoding finished.
    CHECK(model.rowCount() == 5);
    REQUIRE(waitForImports(importer));

    const auto* video = assetByName(lib, QStringLiteral("video_ntsc.mp4"));
    REQUIRE(video);
    CHECK(video->status == model::AssetStatus::Ready);
    CHECK(session.thumbnails().get(video->id).width() == 240); // 4:3 fitted to 320x180
    CHECK(session.thumbnails().get(video->id).height() == 180);

    const auto* image = assetByName(lib, QStringLiteral("image.png"));
    REQUIRE(image);
    CHECK(image->info->kind == MediaKind::Image);
    CHECK_FALSE(session.thumbnails().get(image->id).isNull());

    const auto* audio = assetByName(lib, QStringLiteral("audio.flac"));
    REQUIRE(audio);
    CHECK(audio->status == model::AssetStatus::Ready);
    CHECK(session.thumbnails().get(audio->id).isNull());

    const auto* jp = assetByName(lib, QStringLiteral("日本語の素材.wav"));
    REQUIRE(jp);
    CHECK(jp->status == model::AssetStatus::Ready);

    const auto* broken = assetByName(lib, QStringLiteral("broken.mp4"));
    REQUIRE(broken);
    CHECK(broken->status == model::AssetStatus::Error);
    CHECK_FALSE(broken->error.empty());

    // Model exposes the data the card needs.
    const QModelIndex vIdx = model.indexOf(video->id);
    CHECK(vIdx.data(MediaLibraryModel::SummaryRole).toString() == QStringLiteral("320×240 · 29.97 fps"));
    CHECK(vIdx.data(MediaLibraryModel::DurationTextRole).toString() == QStringLiteral("0:02"));
    CHECK(vIdx.data(Qt::ToolTipRole).toString().contains(QStringLiteral("mpeg4")));
    CHECK_FALSE(vIdx.data(MediaLibraryModel::ThumbnailRole).value<QImage>().isNull());

    // Importing the same files again adds nothing.
    const auto again = importer.importPaths({media("video_ntsc.mp4"), media("image.png")});
    CHECK(again.queued == 0);
    CHECK(again.duplicates == 2);
    CHECK(model.rowCount() == 5);

    // Dragging assets out produces our MIME type with the ids.
    std::unique_ptr<QMimeData> mime(model.mimeData({vIdx}));
    REQUIRE(mime);
    CHECK(QString::fromUtf8(mime->data(MediaLibraryModel::kAssetIdsMimeType)) == fromUtf8(video->id.toString()));
    CHECK(mime->urls().size() == 1);

    // Removing updates the model and drops the thumbnail.
    const auto videoId = video->id;
    REQUIRE(lib.remove(videoId));
    CHECK(model.rowCount() == 4);
    CHECK_FALSE(session.thumbnails().contains(videoId));
}

TEST_CASE("folders are imported recursively", "[media-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("audio.flac"));
    QTemporaryDir tmp;
    QDir(tmp.path()).mkpath(QStringLiteral("sub/deeper"));
    QFile::copy(media("audio.flac"), tmp.filePath(QStringLiteral("a.flac")));
    QFile::copy(media("image.png"), tmp.filePath(QStringLiteral("sub/deeper/b.png")));
    QFile(tmp.filePath(QStringLiteral("sub/readme.txt"))).open(QIODevice::WriteOnly);

    AppSession session;
    const auto s = session.importer().importPaths({tmp.path()});
    CHECK(s.queued == 2);
    CHECK(s.unsupported.isEmpty()); // non-media inside folders is ignored silently
    REQUIRE(waitForImports(session.importer()));
}

TEST_CASE("missing files are detected and can be relinked", "[media-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("audio.flac"));
    QTemporaryDir tmp;
    const QString original = tmp.filePath(QStringLiteral("clip.flac"));
    const QString moved = tmp.filePath(QStringLiteral("moved/clip.flac"));
    QDir(tmp.path()).mkpath(QStringLiteral("moved"));
    REQUIRE(QFile::copy(media("audio.flac"), original));

    AppSession session;
    session.importer().importPaths({original});
    REQUIRE(waitForImports(session.importer()));
    const model::AssetId id = session.library().assets().front().id;

    REQUIRE(QFile::rename(original, moved));
    session.importer().refreshLinkStatus();
    CHECK(session.library().find(id)->status == model::AssetStatus::Missing);
    CHECK(session.libraryModel().indexOf(id).data(MediaLibraryModel::StatusRole).toInt() ==
          static_cast<int>(model::AssetStatus::Missing));

    REQUIRE(session.importer().relink(id, moved));
    REQUIRE(waitForImports(session.importer()));
    CHECK(session.library().find(id)->status == model::AssetStatus::Ready);
    CHECK(session.library().size() == 1);
}

TEST_CASE("destroying the session while imports run is safe", "[media-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_10s.mp4"));
    QTemporaryDir tmp;
    QStringList files;
    for (int i = 0; i < 12; ++i) {
        const QString f = tmp.filePath(QStringLiteral("copy_%1.mp4").arg(i));
        QFile::copy(media("video_10s.mp4"), f);
        files << f;
    }
    for (int round = 0; round < 3; ++round) {
        auto session = std::make_unique<AppSession>();
        session->importer().importPaths(files);
        QApplication::processEvents();
        session.reset(); // must cancel and join workers without crashing
    }
    QApplication::processEvents(); // late queued results must be dropped
    SUCCEED();
}

TEST_CASE("media panel: drag & drop import with visual feedback", "[media-ui]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    AppSession session;
    ActionManager actions;
    registerAppActions(actions);
    MediaPanel panel(actions, session);
    panel.resize(400, 300);
    panel.show();
    QApplication::processEvents();

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(media("image.png")), QUrl::fromLocalFile(media("audio.flac"))});

    QDragEnterEvent enter(QPoint(100, 100), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&panel, &enter);
    CHECK(enter.isAccepted());
    CHECK(panel.isDropHighlighted());

    QDropEvent drop(QPointF(100, 100), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&panel, &drop);
    CHECK(drop.isAccepted());
    CHECK_FALSE(panel.isDropHighlighted());
    CHECK(session.library().size() == 2);
    REQUIRE(waitForImports(session.importer()));
    CHECK(panel.view()->model()->rowCount() == 2);

    // Dragging our own assets back onto the panel is not an import.
    std::unique_ptr<QMimeData> own(session.libraryModel().mimeData({session.libraryModel().index(0)}));
    QDragEnterEvent ownEnter(QPoint(10, 10), Qt::CopyAction, own.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&panel, &ownEnter);
    CHECK_FALSE(ownEnter.isAccepted());

    // Text drags are ignored.
    QMimeData text;
    text.setText(QStringLiteral("hello"));
    QDragEnterEvent textEnter(QPoint(10, 10), Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&panel, &textEnter);
    CHECK_FALSE(textEnter.isAccepted());
}
