#include "../media/TestMedia.h"

#include "AppSession.h"
#include "export/ExportDialog.h"
#include "export/Exporter.h"
#include "media/MediaImportController.h"
#include "media/Paths.h"
#include "preview/FrameRenderer.h"
#include "timeline/TimelineController.h"

#include "destiny/media/AudioDecoder.h"
#include "destiny/media/MediaProbe.h"
#include "destiny/media/MediaWriter.h"
#include "destiny/media/VideoDecoder.h"
#include "destiny/model/Animate.h"
#include "destiny/render/FramePlan.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QComboBox>
#include <QSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <tuple>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>

using namespace destiny;
using namespace destiny::ui;
using destiny::test::mediaPath;

namespace {

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 60000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

model::AssetId importReady(AppSession& s, const char* name)
{
    s.importer().importPaths({toQString(mediaPath(name))});
    REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
    return s.library().assets().back().id;
}

struct Result {
    bool done = false;
    bool ok = false;
    bool cancelled = false;
    QString message;
    QString encoder;
    qint64 lastProgress = 0;
};

void watch(Exporter& e, Result& r)
{
    QObject::connect(&e, &Exporter::finished, [&r](bool ok, bool cancelled, const QString& m, const QString& enc) {
        r.done = true;
        r.ok = ok;
        r.cancelled = cancelled;
        r.message = m;
        r.encoder = enc;
    });
    QObject::connect(&e, &Exporter::progress, [&r](qint64 done, qint64, double) { r.lastProgress = done; });
}

/// True when some H.264 encoder actually opens here (a listed GPU or Media
/// Foundation encoder may be unusable, e.g. on a CI server without them).
bool canEncodeH264()
{
    static const bool ok = [] {
        media::WriterSettings probe;
        probe.path = std::filesystem::temp_directory_path() / "destiny_encoder_probe.mp4";
        probe.width = 64;
        probe.height = 64;
        probe.audio = false;
        std::string error;
        bool opened = media::MediaWriter::open(probe, &error) != nullptr;
        std::error_code ec;
        std::filesystem::remove(probe.path, ec);
        return opened;
    }();
    return ok;
}

bool haveEncoder()
{
    return canEncodeH264();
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

} // namespace

TEST_CASE("export: the file shows what the preview renders, with sound", "[export]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_ntsc.mp4"));
    if (!haveEncoder()) {
        SKIP("no H.264 encoder");
    }
    AppSession s; // 1920x1080, 30 fps
    auto& tc = s.timelineController();
    const auto video = importReady(s, "video_ntsc.mp4"); // 2 s, 440 Hz tone
    REQUIRE(tc.placeAssets({video}, s.timeline().tracks[0].id, 0));
    REQUIRE(tc.addTextClip(s.timeline().tracks[1].id, 0));
    const auto textId = s.timeline().tracks[1].clips[0].id;
    // An animated title: export must evaluate keyframes per frame like the preview.
    REQUIRE(s.editTimeline(QStringLiteral("k"), [&](model::Timeline& tl) {
        auto r = model::edit::setKeyframe(tl, textId, model::param::kX, {0, -600.0, model::Interpolation::Linear});
        return r ? model::edit::setKeyframe(tl, textId, model::param::kX, {59, 600.0, model::Interpolation::Linear}) : r;
    }));
    // Colour effects (effect phase 2) on the video: the export uses the same processing.
    const auto videoId = s.timeline().tracks[0].clips[0].id;
    for (auto [type, key, value] : {std::tuple{model::effect_type::kColor, "temperature", 60.0},
                                    std::tuple{model::effect_type::kColorShift, "strength", 150.0},
                                    std::tuple{model::effect_type::kInvert, "strength", 40.0}}) {
        model::Effect e = model::makeEffect(*model::findEffectInfo(type));
        e.params[key] = value;
        REQUIRE(s.editTimeline(QStringLiteral("fx"), [&](model::Timeline& tl) {
            return model::edit::addEffect(tl, videoId, e, tl.findClip(videoId)->effects.size());
        }));
    }
    const std::int64_t length = exportLength(s.project());
    REQUIRE(length >= 60);

    QTemporaryDir dir;
    ExportOptions o;
    o.path = dir.filePath(QStringLiteral("出力.mp4"));
    o.width = 480; // 25 %
    o.height = 270;
    o.videoBitrateKbps = 6000;
    o.endFrame = length;
    Exporter exporter;
    Result r;
    watch(exporter, r);
    REQUIRE(exporter.start(s.project(), o).isEmpty());
    CHECK(exporter.isRunning());
    REQUIRE(waitUntil([&] { return r.done; }, 120000));
    INFO(r.message.toStdString());
    REQUIRE(r.ok);
    CHECK_FALSE(r.encoder.isEmpty());
    CHECK(r.lastProgress == length);
    CHECK_FALSE(QFileInfo::exists(o.path + QStringLiteral(".part")));

    const auto probe = media::probeMedia(toFsPath(o.path));
    REQUIRE(probe.ok());
    REQUIRE(probe.info->video);
    CHECK(probe.info->video->width == 480);
    CHECK(probe.info->video->height == 270);
    CHECK(*probe.info->video->frameRate == FrameRate::fps30());
    REQUIRE(probe.info->duration);
    CHECK(std::abs(probe.info->duration->toSecondsApprox() - static_cast<double>(length) / 30.0) < 0.05);
    REQUIRE(probe.info->audio);

    // Frames match the preview renderer's output for the same plan.
    std::string error;
    auto dec = media::VideoDecoder::open(toFsPath(o.path), &error);
    REQUIRE(dec);
    FrameRenderer reference;
    AssetPaths paths;
    for (const auto& a : s.library().assets()) {
        paths[a.id] = a.path;
    }
    for (std::int64_t f : {std::int64_t{0}, std::int64_t{30}, length - 1}) {
        const RgbaImage expected = reference.render(render::buildFramePlan(s.project(), f, 480, 270), paths);
        const auto got = dec->frameAt(*frameToTime(f, FrameRate::fps30()));
        REQUIRE(got);
        INFO("frame " << f);
        CHECK(meanAbsDiff(expected, *got) < 4.0); // H.264 is lossy; a wrong frame differs by far more
    }

    // The sound is there at about the source level (stereo tone at -3 dB of 1/8).
    auto adec = media::AudioDecoder::open(toFsPath(o.path), 48000, &error);
    REQUIRE(adec);
    std::vector<float> pcm(24000 * 2);
    REQUIRE(adec->read(*Time::fromSeconds(1), pcm.data(), 24000, &error));
    float peak = 0;
    for (float v : pcm) {
        peak = std::max(peak, std::abs(v));
    }
    CHECK(peak > 0.06f);
    CHECK(peak < 0.14f);
}

TEST_CASE("export: cancel, missing media and write errors leave no files", "[export]")
{
    DESTINY_REQUIRE_MEDIA(mediaPath("video_10s.mp4"));
    if (!haveEncoder()) {
        SKIP("no H.264 encoder");
    }
    AppSession s;
    auto& tc = s.timelineController();
    const auto video = importReady(s, "video_10s.mp4");
    REQUIRE(tc.placeAssets({video}, s.timeline().tracks[0].id, 0));
    QTemporaryDir dir;

    // Cancel right away.
    {
        ExportOptions o;
        o.path = dir.filePath(QStringLiteral("cancel.mp4"));
        o.width = 1920;
        o.height = 1080;
        o.endFrame = exportLength(s.project());
        Exporter exporter;
        Result r;
        watch(exporter, r);
        REQUIRE(exporter.start(s.project(), o).isEmpty());
        CHECK_FALSE(exporter.start(s.project(), o).isEmpty()); // one at a time
        exporter.cancel();
        REQUIRE(waitUntil([&] { return r.done; }));
        CHECK(r.cancelled);
        CHECK_FALSE(r.ok);
        CHECK_FALSE(QFileInfo::exists(o.path));
        CHECK_FALSE(QFileInfo::exists(o.path + QStringLiteral(".part")));
    }
    // Unwritable destination.
    {
        ExportOptions o;
        o.path = dir.filePath(QStringLiteral("no/such/folder/x.mp4"));
        o.width = 320;
        o.height = 180;
        o.endFrame = 10;
        Exporter exporter;
        Result r;
        watch(exporter, r);
        REQUIRE(exporter.start(s.project(), o).isEmpty());
        REQUIRE(waitUntil([&] { return r.done; }));
        CHECK_FALSE(r.ok);
        CHECK_FALSE(r.cancelled);
        CHECK_FALSE(r.message.isEmpty());
    }
    // Invalid settings are refused before starting.
    {
        Exporter exporter;
        ExportOptions o;
        o.path = dir.filePath(QStringLiteral("x.mp4"));
        o.width = 321;
        o.height = 180;
        o.endFrame = 10;
        CHECK_FALSE(exporter.start(s.project(), o).isEmpty());
        o.width = 320;
        o.endFrame = 0;
        CHECK_FALSE(exporter.start(s.project(), o).isEmpty());
    }
    // Missing media blocks the export with the file name.
    {
        QTemporaryDir other;
        const QString copy = other.filePath(QStringLiteral("消える素材.mp4"));
        REQUIRE(QFile::copy(toQString(mediaPath("frames_30.mp4")), copy));
        const auto asset = [&] {
            s.importer().importPaths({copy});
            REQUIRE(waitUntil([&] { return s.importer().pendingJobs() == 0; }, 30000));
            return s.library().assets().back().id;
        }();
        REQUIRE(tc.placeAssets({asset}, s.timeline().tracks[1].id, 0));
        REQUIRE(QFile::remove(copy));
        s.importer().refreshLinkStatus();
        const QString blockers = exportBlockers(s.project());
        CHECK(blockers.contains(QStringLiteral("消える素材.mp4")));
        Exporter exporter;
        ExportOptions o;
        o.path = dir.filePath(QStringLiteral("y.mp4"));
        o.width = 320;
        o.height = 180;
        o.endFrame = 10;
        CHECK(exporter.start(s.project(), o) == blockers);
    }
}

TEST_CASE("export dialog: defaults and a complete run", "[export]")
{
    if (!haveEncoder()) {
        SKIP("no H.264 encoder");
    }
    CHECK(ExportDialog::suggestedVideoKbps(1920, 1080, 30.0) == 12000);
    CHECK(ExportDialog::suggestedVideoKbps(3840, 2160, 60.0) == 96000);
    CHECK(ExportDialog::suggestedVideoKbps(640, 360, 30.0) == 1500);

    AppSession s;
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    ExportDialog dialog(s);
    ExportOptions o = dialog.options();
    CHECK(o.path.endsWith(QStringLiteral(".mp4")));
    CHECK(o.width == 1920);
    CHECK(o.height == 1080);
    CHECK(o.videoBitrateKbps == 12000);
    CHECK(o.endFrame == exportLength(s.project()));

    QTemporaryDir dir;
    dialog.findChild<QLineEdit*>(QStringLiteral("export.path"))->setText(dir.filePath(QStringLiteral("dialog")));
    dialog.findChild<QComboBox*>(QStringLiteral("export.size"))->setCurrentIndex(3); // 25 %
    dialog.startExport();
    REQUIRE(waitUntil([&] { return !dialog.exporter().isRunning() && !dialog.resultMessage().isEmpty(); }, 120000));
    INFO(dialog.resultMessage().toStdString());
    CHECK(dialog.succeeded());
    CHECK(QFileInfo::exists(dir.filePath(QStringLiteral("dialog.mp4")))); // extension added
}

TEST_CASE("export: other frame rates and the presets", "[export]")
{
    const FrameRate r30 = FrameRate::fps30();
    const FrameRate r60 = FrameRate::fps60();
    const FrameRate ntsc = *FrameRate::create(30000, 1001);
    const FrameRate r24 = *FrameRate::create(24, 1);
    CHECK(outputFrameCount(60, r30, r60) == 120);
    CHECK(outputFrameCount(60, r30, r30) == 60);
    CHECK(outputFrameCount(60, r30, ntsc) == 60); // 2.000 s needs 59.94 -> 60 frames
    CHECK(outputFrameCount(300, r30, r24) == 240);
    CHECK(outputFrameCount(0, r30, r60) == 0);
    CHECK(projectFrameFor(0, r30, r60) == 0);
    CHECK(projectFrameFor(1, r30, r60) == 0); // repeated
    CHECK(projectFrameFor(2, r30, r60) == 1);
    CHECK(projectFrameFor(5, r30, r24) == 6); // 5/24 s = 6.25 frames of 30

    if (!haveEncoder()) {
        SKIP("no H.264 encoder");
    }
    AppSession s;
    REQUIRE(s.timelineController().addTextClip(s.timeline().tracks[0].id, 0));
    const std::int64_t length = exportLength(s.project());

    // 60 fps from a 30 fps project: twice the frames, same length.
    QTemporaryDir dir;
    ExportOptions o;
    o.path = dir.filePath(QStringLiteral("60.mp4"));
    o.width = 320;
    o.height = 180;
    o.endFrame = length;
    o.frameRate = r60;
    Exporter exporter;
    Result r;
    watch(exporter, r);
    REQUIRE(exporter.start(s.project(), o).isEmpty());
    REQUIRE(waitUntil([&] { return r.done; }, 120000));
    INFO(r.message.toStdString());
    REQUIRE(r.ok);
    CHECK(r.lastProgress == length * 2);
    const auto probe = media::probeMedia(toFsPath(o.path));
    REQUIRE(probe.ok());
    CHECK(*probe.info->video->frameRate == r60);
    CHECK(std::abs(probe.info->duration->toSecondsApprox() - static_cast<double>(length) / 30.0) < 0.05);

    // Presets.
    ExportDialog dialog(s);
    REQUIRE(ExportDialog::presets().size() == 3);
    REQUIRE(dialog.selectPreset(0));
    CHECK(dialog.options().width == 1920);
    CHECK(*dialog.options().frameRate == r60);
    REQUIRE(dialog.selectPreset(2));
    CHECK(dialog.options().width == 1280);
    CHECK(dialog.options().height == 720);
    CHECK(*dialog.options().frameRate == r30);
    CHECK(dialog.options().videoBitrateKbps == ExportDialog::suggestedVideoKbps(1280, 720, 30.0));

    // A 4:3 project cannot use the 16:9 presets.
    model::RenderSettings square = s.project().settings;
    square.width = 1440;
    square.height = 1080;
    AppSession other;
    REQUIRE(other.changeSettings(square).isEmpty());
    ExportDialog dialog43(other);
    CHECK_FALSE(dialog43.selectPreset(1));
}

TEST_CASE("export dialog: NVENC settings", "[export][nvenc]")
{
    AppSession s;
    ExportDialog dialog(s);
    bool listed = false;
    for (const auto& e : media::availableH264Encoders()) {
        listed = listed || e.name == "h264_nvenc";
    }
    auto* box = dialog.findChild<QWidget*>(QStringLiteral("export.nvenc"));
    REQUIRE(box);
    CHECK(box->isVisibleTo(&dialog) == listed);
    if (!listed) {
        SKIP("this FFmpeg build has no NVENC");
    }
    CHECK(dialog.options().nvenc == media::NvencSettings{});
    dialog.findChild<QComboBox*>(QStringLiteral("export.nvPreset"))->setCurrentIndex(6);
    dialog.findChild<QComboBox*>(QStringLiteral("export.nvRate"))->setCurrentIndex(1);
    auto* quality = dialog.findChild<QSpinBox*>(QStringLiteral("export.nvQuality"));
    CHECK(quality->isEnabled());
    quality->setValue(18);
    dialog.findChild<QSpinBox*>(QStringLiteral("export.nvBFrames"))->setValue(0);
    const media::NvencSettings n = dialog.options().nvenc;
    CHECK(n.preset == 7);
    CHECK(n.rateControl == media::NvencSettings::RateControl::ConstantQuality);
    CHECK(n.quality == 18);
    CHECK(n.bFrames == 0);
    // Choosing another encoder explicitly disables the NVENC settings.
    auto* encoder = dialog.findChild<QComboBox*>(QStringLiteral("export.encoder"));
    for (int i = 0; i < encoder->count(); ++i) {
        if (!encoder->itemData(i).toString().isEmpty() && encoder->itemData(i).toString() != QStringLiteral("h264_nvenc")) {
            encoder->setCurrentIndex(i);
            CHECK_FALSE(box->isEnabled());
            break;
        }
    }
}
