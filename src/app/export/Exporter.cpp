#include "Exporter.h"

#include "audio/AudioEngine.h"
#include "media/Paths.h"
#include "preview/FrameRenderer.h"

#include "destiny/core/MulDiv.h"
#include "destiny/media/MediaWriter.h"
#include "destiny/render/AudioPlan.h"
#include "destiny/render/FramePlan.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QStringList>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // windows.h must not define min/max macros (std::max below)
#endif
#include <objbase.h> // COM: the Media Foundation encoder runs on this thread
#endif

#include <algorithm>
#include <filesystem>
#include <set>
#include <system_error>

namespace destiny::ui {

using namespace destiny::model;

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("Exporter", text);
}

/// First sample at or after the start of `frame` (the same rounding as the mixer).
std::int64_t firstSampleOf(std::int64_t frame, const FrameRate& rate, int sampleRate)
{
    const Time t = frameToTime(frame, rate).value_or(Time::zero());
    return mulDiv(t.ticks(), sampleRate, Time::kTicksPerSecond, Rounding::Ceil).value_or(0);
}

} // namespace

std::int64_t outputFrameCount(std::int64_t projectFrames, const FrameRate& projectRate, const FrameRate& outRate)
{
    if (projectFrames <= 0) {
        return 0;
    }
    const Time end = frameToTime(projectFrames, projectRate).value_or(Time::zero());
    // Smallest n with frameToTime(n, outRate) >= end.
    const std::int64_t last = timeToFrame(Time::fromTicks(end.ticks() - 1), outRate).value_or(0);
    return last + 1;
}

std::int64_t projectFrameFor(std::int64_t outFrame, const FrameRate& projectRate, const FrameRate& outRate)
{
    const Time t = frameToTime(outFrame, outRate).value_or(Time::zero());
    return timeToFrame(t, projectRate).value_or(0);
}

std::int64_t exportLength(const Project& project)
{
    return project.mainScene().timeline.endFrame();
}

QString exportBlockers(const Project& project)
{
    std::set<AssetId> used;
    for (const auto& track : project.mainScene().timeline.tracks) {
        for (const auto& c : track.clips) {
            if (c.asset && c.enabled) {
                used.insert(*c.asset);
            }
        }
    }
    QStringList problems;
    for (const auto& id : used) {
        const MediaAsset* a = project.assets().find(id);
        if (!a) {
            continue;
        }
        switch (a->status) {
        case AssetStatus::Ready: break;
        case AssetStatus::Analyzing: problems << tr("%1（解析中）").arg(toQString(a->path.filename())); break;
        case AssetStatus::Missing: problems << tr("%1（ファイルが見つかりません）").arg(toQString(a->path.filename())); break;
        case AssetStatus::Error: problems << tr("%1（読み込めません）").arg(toQString(a->path.filename())); break;
        }
    }
    if (problems.isEmpty()) {
        return {};
    }
    return tr("次の素材が使えないため書き出せません。素材パネルでリンクし直すか、クリップを削除してください。\n・%1")
        .arg(problems.join(QStringLiteral("\n・")));
}

Exporter::Exporter(QObject* parent) : QObject(parent) {}

Exporter::~Exporter()
{
    cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

QString Exporter::start(const Project& project, const ExportOptions& options)
{
    if (m_running) {
        return tr("書き出し中です");
    }
    if (options.path.isEmpty()) {
        return tr("保存先を指定してください");
    }
    if (options.endFrame <= options.startFrame) {
        return tr("書き出す範囲が空です（タイムラインにクリップがありません）");
    }
    if (options.width <= 0 || options.height <= 0 || options.width % 2 || options.height % 2) {
        return tr("解像度は幅・高さとも 2 の倍数にしてください");
    }
    if (const QString blockers = exportBlockers(project); !blockers.isEmpty()) {
        return blockers;
    }
    // Snapshot: the worker never touches the live document.
    auto data = std::make_shared<ProjectData>();
    data->settings = project.settings;
    data->assets = project.assets().assets();
    data->scenes = project.scenes();

    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_cancel = false;
    m_running = true;
    m_thread = std::thread([this, data, options] { run(data, options); });
    return {};
}

void Exporter::cancel()
{
    m_cancel = true;
}

void Exporter::run(std::shared_ptr<ProjectData> data, ExportOptions options)
{
#ifdef _WIN32
    // Media Foundation (h264_mf) and the GPU encoders' MFTs need COM on the
    // calling thread. Uninitialized when the thread ends.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    struct ComGuard {
        bool active;
        ~ComGuard()
        {
            if (active) {
                CoUninitialize();
            }
        }
    } comGuard{SUCCEEDED(com)};
#endif
    Project project;
    project.assign(std::move(*data));
    const auto& st = project.settings;
    const std::filesystem::path finalPath = toFsPath(options.path);
    std::filesystem::path tempPath = finalPath;
    tempPath += ".part";

    auto done = [this](bool ok, bool cancelled, const QString& message, const QString& encoder) {
        m_running = false;
        QMetaObject::invokeMethod(
            this, [this, ok, cancelled, message, encoder] { emit finished(ok, cancelled, message, encoder); },
            Qt::QueuedConnection);
    };
    auto removeTemp = [&] {
        std::error_code ec;
        std::filesystem::remove(tempPath, ec);
    };

    media::WriterSettings ws;
    ws.path = tempPath;
    ws.width = options.width;
    ws.height = options.height;
    const FrameRate outRate = options.frameRate.value_or(st.frameRate);
    ws.frameRate = outRate;
    ws.videoBitrateKbps = options.videoBitrateKbps;
    ws.encoder = options.encoder;
    ws.encoderOptions["h264_nvenc"] = media::nvencOptions(options.nvenc, options.videoBitrateKbps);
    ws.audio = options.audio;
    ws.sampleRate = st.sampleRate;
    ws.audioBitrateKbps = options.audioBitrateKbps;
    std::string error;
    auto writer = media::MediaWriter::open(ws, &error);
    if (!writer) {
        removeTemp();
        done(false, false, fromUtf8(error), {});
        return;
    }
    const QString encoder = fromUtf8(writer->videoEncoderName());

    FrameRenderer frames;
    AssetPaths paths;
    for (const auto& a : project.assets().assets()) {
        paths[a.id] = a.path;
    }
    AudioEngine audio; // used only for mixing (render); no device is opened
    audio.setTimeline(std::make_shared<render::AudioTimeline>(render::buildAudioTimeline(project)));
    std::vector<float> pcm;

    const std::int64_t projectFrames = options.endFrame - options.startFrame;
    const std::int64_t total = outputFrameCount(projectFrames, st.frameRate, outRate);
    // Sound starts at the range start; output frame k covers its own time span.
    const std::int64_t firstSample = firstSampleOf(options.startFrame, st.frameRate, st.sampleRate);
    QElapsedTimer clock;
    clock.start();
    qint64 lastReport = -1000;
    for (std::int64_t i = 0; i < total; ++i) {
        if (m_cancel) {
            writer.reset();
            removeTemp();
            done(false, true, tr("書き出しを中止しました"), encoder);
            return;
        }
        const std::int64_t frame = options.startFrame + std::min(projectFrames - 1, projectFrameFor(i, st.frameRate, outRate));
        const render::FramePlan plan = render::buildFramePlan(project, frame, options.width, options.height);
        const RgbaImage image = frames.render(plan, paths);
        bool ok = writer->writeVideo(image, &error);
        if (ok && options.audio) {
            const std::int64_t s0 = firstSample + firstSampleOf(i, outRate, st.sampleRate);
            const std::int64_t s1 = firstSample + firstSampleOf(i + 1, outRate, st.sampleRate);
            pcm.assign(static_cast<std::size_t>((s1 - s0) * 2), 0.0f);
            audio.render(s0, s1 - s0, pcm.data());
            ok = writer->writeAudio(pcm.data(), s1 - s0, &error);
        }
        if (!ok) {
            writer.reset();
            removeTemp();
            done(false, false, fromUtf8(error), encoder);
            return;
        }
        if (clock.elapsed() - lastReport >= 100 || i + 1 == total) {
            lastReport = clock.elapsed();
            const double fps = static_cast<double>(i + 1) * 1000.0 / static_cast<double>(std::max<qint64>(1, clock.elapsed()));
            const qint64 doneFrames = i + 1;
            QMetaObject::invokeMethod(
                this, [this, doneFrames, total, fps] { emit progress(doneFrames, total, fps); }, Qt::QueuedConnection);
        }
    }
    if (!writer->finish(&error)) {
        writer.reset();
        removeTemp();
        done(false, false, fromUtf8(error), encoder);
        return;
    }
    writer.reset();
    std::error_code ec;
    std::filesystem::rename(tempPath, finalPath, ec);
    if (ec) {
        removeTemp();
        done(false, false, tr("書き出したファイルを保存先に移せませんでした（%1）").arg(fromUtf8(ec.message())), encoder);
        return;
    }
    QString note;
    if (!frames.mediaErrors().empty()) {
        QStringList names;
        for (const auto& [name, err] : frames.mediaErrors()) {
            names << fromUtf8(name);
        }
        note = tr("一部の素材を読み込めなかったため、代わりの表示で書き出しました：%1").arg(names.join(QStringLiteral("、")));
    }
    done(true, false, note, encoder);
}

} // namespace destiny::ui
