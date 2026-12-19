// Camera phase 7: export. The exported video must show exactly what the
// preview shows with cameras: 3D objects, camera position / angle / zoom /
// angle of view, keyframes, target layers, depth and compositing.

#include "../media/TestMedia.h"

#include "AppSession.h"
#include "export/Exporter.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/FrameRenderer.h"
#include "timeline/TimelineController.h"

#include "destiny/media/MediaWriter.h"
#include "destiny/media/VideoDecoder.h"
#include "destiny/model/Animate.h"
#include "destiny/model/CameraTargets.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>
#include <filesystem>
#include <functional>
#include <memory>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 120000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

bool canEncodeH264()
{
    static const bool ok = [] {
        media::WriterSettings probe;
        probe.path = std::filesystem::temp_directory_path() / "destiny_camera_encoder_probe.mp4";
        probe.width = 64;
        probe.height = 64;
        probe.audio = false;
        std::string error;
        const bool opened = media::MediaWriter::open(probe, &error) != nullptr;
        std::error_code ec;
        std::filesystem::remove(probe.path, ec);
        return opened;
    }();
    return ok;
}

double meanAbsDiff(const RgbaImage& a, const RgbaImage& b)
{
    double sum = 0;
    for (std::size_t i = 0; i < a.pixels.size(); i += 4) {
        for (std::size_t c = 0; c < 3; ++c) {
            sum += std::abs(int(a.pixels[i + c]) - int(b.pixels[i + c]));
        }
    }
    return sum / static_cast<double>(a.pixels.size() / 4 * 3);
}

struct Done {
    bool done = false;
    bool ok = false;
    QString message;
};

/// The scene of the camera specification, on 5 layers:
///   1 camera (animated: orbits with Smooth keyframes, zoom with a Bezier curve,
///     looks at the centre), films 2 layers
///   2, 3 extended pictures crossing in an X (depth)
///   4 extended picture outside the camera's range (default camera)
///   5 standard text (never filmed)
struct CameraScene {
    model::ClipId camera;
    std::vector<model::ClipId> objects;
};

CameraScene buildScene(AppSession& s)
{
    auto& tc = s.timelineController();
    s.importer().importPaths({toQString(mediaPath("image.png"))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    const auto image = s.library().assets().back().id;
    while (std::count_if(s.timeline().tracks.begin(), s.timeline().tracks.end(),
                         [](const model::Track& t) { return t.kind == model::TrackKind::Video; }) < 5) {
        REQUIRE(tc.addTrack(model::TrackKind::Video, 0));
    }
    std::vector<model::TrackId> layers;
    for (const auto& t : s.timeline().tracks) {
        if (t.kind == model::TrackKind::Video) {
            layers.push_back(t.id);
        }
    }
    CameraScene scene;
    REQUIRE(tc.addCameraClip(layers[0], 0));
    scene.camera = s.timeline().findTrack(layers[0])->clips.front().id;
    for (int i = 1; i <= 3; ++i) {
        REQUIRE(tc.placeAssets({image}, layers[static_cast<std::size_t>(i)], 0));
        scene.objects.push_back(s.timeline().findTrack(layers[static_cast<std::size_t>(i)])->clips.front().id);
    }
    REQUIRE(tc.addTextClip(layers[4], 0));
    scene.objects.push_back(s.timeline().findTrack(layers[4])->clips.front().id);

    REQUIRE(s.editTimeline(QStringLiteral("scene"), [&](model::Timeline& tl) {
        using namespace model;
        const ClipId cam = scene.camera;
        CameraSettings c;
        c.useTarget = true;
        c.targetLayers = 2;
        if (auto r = edit::setCamera(tl, cam, c); !r) {
            return r;
        }
        // Make every clip 60 frames long.
        for (auto& t : tl.tracks) {
            for (auto& clip : t.clips) {
                clip.duration = 60;
            }
        }
        for (auto [frame, x, z] : {std::tuple{0, 1100.0, -900.0}, std::tuple{30, 0.0, -1400.0},
                                   std::tuple{59, -1100.0, -900.0}}) {
            if (auto r = edit::setKeyframe(tl, cam, param::kCameraX, {frame, x, Interpolation::Smooth}); !r) {
                return r;
            }
            if (auto r = edit::setKeyframe(tl, cam, param::kCameraZ, {frame, z, Interpolation::Smooth}); !r) {
                return r;
            }
        }
        if (auto r = edit::setKeyframe(tl, cam, param::kCameraZoom, {0, 1.0}); !r) {
            return r;
        }
        if (auto r = edit::setKeyframe(tl, cam, param::kCameraZoom, {59, 1.6}); !r) {
            return r;
        }
        if (auto r = edit::setKeyframeBezier(tl, cam, param::kCameraZoom, 0, {0.42, 0.0, 0.58, 1.0}); !r) {
            return r;
        }
        const double rotations[] = {35.0, -35.0, 0.0};
        for (std::size_t i = 0; i < 3; ++i) {
            Transform t;
            t.scaleX = t.scaleY = i == 2 ? 0.3 : 0.6;
            t.rotationY = rotations[i];
            t.x = i == 2 ? 600.0 : 0.0;
            t.y = i == 2 ? -300.0 : 0.0;
            if (auto r = edit::setRenderMode(tl, scene.objects[i], RenderMode::Extended); !r) {
                return r;
            }
            if (auto r = edit::setTransform(tl, scene.objects[i], t); !r) {
                return r;
            }
        }
        Transform text;
        text.y = 400;
        return edit::setTransform(tl, scene.objects[3], text);
    }));
    return scene;
}

/// A copy of a project, made the way the exporter copies it.
std::unique_ptr<model::Project> copyOf(const model::Project& project)
{
    model::ProjectData data;
    data.settings = project.settings;
    data.assets = project.assets().assets();
    data.scenes = project.scenes();
    auto p = std::make_unique<model::Project>();
    p->assign(std::move(data));
    return p;
}

AssetPaths pathsOf(AppSession& s)
{
    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    return paths;
}

} // namespace

TEST_CASE("camera export: the file shows what the preview shows", "[camera][camera-export][export]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    if (!canEncodeH264()) {
        SKIP("no H.264 encoder");
    }
    AppSession s; // 1920x1080, 30 fps
    const CameraScene scene = buildScene(s);
    const auto& tl = s.timeline();
    // The rules hold before exporting: layers 2 and 3 filmed, 4 and 5 not.
    CHECK(model::filmedClips(tl, 0) == std::vector<model::ClipId>{scene.objects[0], scene.objects[1]});

    const std::int64_t length = exportLength(s.project());
    REQUIRE(length == 60);
    QTemporaryDir dir;
    ExportOptions o;
    o.path = dir.filePath(QStringLiteral("camera.mp4"));
    o.width = 640;
    o.height = 360;
    o.videoBitrateKbps = 8000;
    o.audio = false;
    o.endFrame = length;
    Exporter exporter;
    Done d;
    QObject::connect(&exporter, &Exporter::finished, [&d](bool ok, bool, const QString& m, const QString&) {
        d.done = true;
        d.ok = ok;
        d.message = m;
    });
    REQUIRE(exporter.start(s.project(), o).isEmpty());

    // Editing during the export does not change what is exported (the project is copied at the start).
    const auto beforePtr = copyOf(s.project());
    const model::Project& before = *beforePtr;
    REQUIRE(s.editTimeline(QStringLiteral("during"), [&](model::Timeline& t) {
        model::CameraSettings c = t.findClip(scene.camera)->camera;
        c.targetLayers = 1;
        return model::edit::setCamera(t, scene.camera, c);
    }));
    REQUIRE(s.editTimeline(QStringLiteral("during2"), [&](model::Timeline& t) {
        return model::edit::clearAnimation(t, scene.camera, model::param::kCameraX, 0);
    }));

    REQUIRE(waitUntil([&] { return d.done; }));
    INFO(d.message.toStdString());
    REQUIRE(d.ok);

    std::string error;
    auto dec = media::VideoDecoder::open(toFsPath(o.path), &error);
    REQUIRE(dec);
    FrameRenderer reference;
    const AssetPaths paths = pathsOf(s);
    // A reference without the camera (switched off), to prove the camera is in the file.
    const auto noCameraPtr = copyOf(before);
    model::Project& noCamera = *noCameraPtr;
    REQUIRE(model::edit::setRenderMode(noCamera.mainScene().timeline, scene.objects[0], model::RenderMode::Extended));
    for (auto& t : noCamera.mainScene().timeline.tracks) {
        for (auto& c : t.clips) {
            if (c.kind == model::ClipKind::Camera) {
                c.enabled = false;
            }
        }
    }
    std::vector<RgbaImage> got;
    for (std::int64_t f : {std::int64_t{0}, std::int64_t{15}, std::int64_t{30}, std::int64_t{45}, length - 1}) {
        INFO("frame " << f);
        const RgbaImage expected = reference.render(render::buildFramePlan(before, f, 640, 360), paths);
        const auto frame = dec->frameAt(*frameToTime(f, FrameRate::fps30()));
        REQUIRE(frame);
        CHECK(meanAbsDiff(expected, *frame) < 4.0); // H.264 is lossy; a wrong camera differs by far more
        const RgbaImage without = reference.render(render::buildFramePlan(noCamera, f, 640, 360), paths);
        CHECK(meanAbsDiff(without, *frame) > 12.0);
        // Not the project as edited during the export.
        if (f == 15) {
            const RgbaImage edited = reference.render(render::buildFramePlan(s.project(), f, 640, 360), paths);
            CHECK(meanAbsDiff(edited, *frame) > 8.0);
        }
        got.push_back(*frame);
    }
    // The camera moves: consecutive exported frames differ.
    for (std::size_t i = 1; i < got.size(); ++i) {
        CHECK(meanAbsDiff(got[i - 1], got[i]) > 8.0);
    }

    // Visual check (optional): the five exported frames side by side.
    const QString out = qEnvironmentVariable("DESTINY_VISUAL_DIR");
    if (!out.isEmpty()) {
        QImage strip(5 * 320, 180, QImage::Format_RGBA8888);
        QPainter painter(&strip);
        for (std::size_t i = 0; i < got.size(); ++i) {
            const QImage q(got[i].pixels.data(), got[i].width, got[i].height, got[i].width * 4,
                           QImage::Format_RGBA8888);
            painter.drawImage(QRect(static_cast<int>(i) * 320, 0, 320, 180), q);
        }
        painter.end();
        strip.save(out + QStringLiteral("/16_exported_frames.png"));
    }
}

TEST_CASE("camera export: other sizes and frame rates use the same camera", "[camera][camera-export][export]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("image.png"));
    if (!canEncodeH264()) {
        SKIP("no H.264 encoder");
    }
    AppSession s;
    buildScene(s);
    QTemporaryDir dir;
    ExportOptions o;
    o.path = dir.filePath(QStringLiteral("camera_small.mp4"));
    o.width = 320; // the canvas scale changes: positions, focal length and depth scale with it
    o.height = 180;
    o.videoBitrateKbps = 4000;
    o.audio = false;
    o.endFrame = exportLength(s.project());
    o.frameRate = FrameRate::fps24(); // output frames sample the project frames
    Exporter exporter;
    Done d;
    QObject::connect(&exporter, &Exporter::finished, [&d](bool ok, bool, const QString& m, const QString&) {
        d.done = true;
        d.ok = ok;
        d.message = m;
    });
    REQUIRE(exporter.start(s.project(), o).isEmpty());
    REQUIRE(waitUntil([&] { return d.done; }));
    INFO(d.message.toStdString());
    REQUIRE(d.ok);

    std::string error;
    auto dec = media::VideoDecoder::open(toFsPath(o.path), &error);
    REQUIRE(dec);
    FrameRenderer reference;
    const AssetPaths paths = pathsOf(s);
    for (std::int64_t out : {std::int64_t{0}, std::int64_t{20}, std::int64_t{40}}) {
        const std::int64_t projectFrame = projectFrameFor(out, FrameRate::fps30(), FrameRate::fps24());
        INFO("output frame " << out << " = project frame " << projectFrame);
        const RgbaImage expected = reference.render(render::buildFramePlan(s.project(), projectFrame, 320, 180), paths);
        const auto frame = dec->frameAt(*frameToTime(out, FrameRate::fps24()));
        REQUIRE(frame);
        CHECK(meanAbsDiff(expected, *frame) < 5.0);
    }
    // The small export is the large picture scaled down (the camera does not depend on the size).
    FrameRenderer large;
    const RgbaImage big = large.render(render::buildFramePlan(s.project(), 30, 1280, 720), paths);
    const QImage scaled = QImage(big.pixels.data(), big.width, big.height, big.width * 4, QImage::Format_RGBA8888)
                              .scaled(320, 180, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGBA8888);
    RgbaImage down(320, 180, 0, 0, 0, 255);
    for (int y = 0; y < 180; ++y) {
        std::memcpy(down.pixel(0, y), scaled.constScanLine(y), 320 * 4);
    }
    const RgbaImage small = reference.render(render::buildFramePlan(s.project(), 30, 320, 180), paths);
    CHECK(meanAbsDiff(down, small) < 6.0);
}
