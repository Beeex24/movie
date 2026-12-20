#include "AppSession.h"

#include "custom/CustomObjects.h"
#include "custom/LuaCustomObjects.h"

#include <cstdio>
#include <mutex>

#include "destiny/model/Backup.h"
#include "destiny/render/EffectDefinition.h"

#include "media/MediaImportController.h"
#include "media/MediaLibraryModel.h"
#include "media/Paths.h"
#include "media/ThumbnailCache.h"
#include "media/WaveformCache.h"
#include "playback/PlaybackController.h"
#include "timeline/TimelineController.h"

#include "destiny/model/ProjectSerializer.h"

#include <QFileInfo>

#include <chrono>
#include <QGuiApplication>

namespace destiny::ui {

namespace {
/// Built-in effects must be known before any project is opened or rendered.
QObject* registeringEffects(QObject* parent)
{
    render::registerBuiltinEffects();
    registerBuiltinCustomObjects();
    // Lua custom objects: next to the program and in the user's folder (once).
    static std::once_flag scripts;
    std::call_once(scripts, [] {
        for (const auto& folder : customObjectScriptFolders()) {
            const auto report = loadCustomObjectScripts(folder);
            for (const auto& e : report.errors) {
                std::fprintf(stderr, "custom object script: %s\n", e.c_str());
            }
        }
    });
    return parent;
}
} // namespace

AppSession::AppSession(QObject* parent)
    : QObject(registeringEffects(parent)),
      m_thumbnails(std::make_unique<ThumbnailCache>()),
      m_waveforms(std::make_unique<WaveformCache>()),
      m_libraryModel(std::make_unique<MediaLibraryModel>(m_project.assets(), *m_thumbnails)),
      m_importer(std::make_unique<MediaImportController>(m_project.assets(), *m_thumbnails, *m_waveforms)),
      m_timeline(std::make_unique<TimelineController>(*this)),
      m_playback(std::make_unique<PlaybackController>(*this))
{
    m_history.setOnChanged([this] { emit historyChanged(); });

    // Files may be moved/renamed while the user is in Explorer: re-check
    // links whenever the application becomes active again.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            m_importer->refreshLinkStatus();
        }
    });

    connect(m_importer.get(), &MediaImportController::allJobsFinished, this, [this] {
        int errors = 0;
        for (const auto& a : library().assets()) {
            errors += a.status == model::AssetStatus::Error ? 1 : 0;
        }
        emit statusMessage(errors == 0 ? tr("素材の解析が完了しました")
                                       : tr("素材の解析が完了しました（読み込めないファイル %1 件）").arg(errors),
                           5000);
    });
}

AppSession::~AppSession() = default;

model::EditContext AppSession::editContext() const
{
    model::EditContext ctx;
    ctx.frameRate = m_project.settings.frameRate;
    const model::MediaLibrary* lib = &m_project.assets();
    ctx.assetDuration = [lib](const model::AssetId& id) -> std::optional<Time> {
        const model::MediaAsset* a = lib->find(id);
        return (a && a->info) ? a->info->duration : std::nullopt;
    };
    return ctx;
}

model::EditResult AppSession::editTimeline(const QString& label,
                                           const std::function<model::EditResult(model::Timeline&)>& fn,
                                           const std::string& mergeKey)
{
    model::Timeline next = timeline();
    model::EditResult result = fn(next);
    if (!result) {
        emit statusMessage(fromUtf8(result.error), 5000);
        return result;
    }
    if (next == timeline()) {
        return result; // nothing changed: no undo step
    }
    model::Scene& scene = m_project.mainScene();
    m_history.execute(std::make_unique<model::TimelineChangeCommand>(label.toStdString(), scene.id, scene.timeline,
                                                                     std::move(next), mergeKey),
                      m_project);
    emit timelineChanged();
    return result;
}

QString AppSession::changeSettings(const model::RenderSettings& settings)
{
    if (settings == m_project.settings) {
        return {};
    }
    if (settings.width < 16 || settings.height < 16 || settings.width > 16384 || settings.height > 16384 ||
        settings.width % 2 != 0 || settings.height % 2 != 0) {
        return tr("解像度は 16〜16384 の偶数で指定してください");
    }
    if (!(settings.frameRate == m_project.settings.frameRate) && timeline().clipCount() > 0) {
        return tr("クリップがあるタイムラインではフレームレートを変更できません");
    }
    m_history.execute(std::make_unique<model::SettingsChangeCommand>(m_project.settings, settings), m_project);
    emit settingsChanged();
    emit timelineChanged();
    return {};
}

void AppSession::undo()
{
    const QString label = fromUtf8(m_history.undoLabel());
    if (m_history.undo(m_project)) {
        emit settingsChanged();
        emit timelineChanged();
        emit statusMessage(tr("元に戻しました：%1").arg(label), 3000);
    }
}

void AppSession::redo()
{
    const QString label = fromUtf8(m_history.redoLabel());
    if (m_history.redo(m_project)) {
        emit settingsChanged();
        emit timelineChanged();
        emit statusMessage(tr("やり直しました：%1").arg(label), 3000);
    }
}

void AppSession::importPaths(const QStringList& paths)
{
    const auto s = m_importer->importPaths(paths);
    QStringList parts;
    if (s.queued > 0) {
        parts << tr("%1 件を読み込み中…").arg(s.queued);
    }
    if (s.duplicates > 0) {
        parts << tr("%1 件は読み込み済み").arg(s.duplicates);
    }
    if (!s.unsupported.isEmpty()) {
        parts << tr("非対応の形式 %1 件（%2）").arg(s.unsupported.size()).arg(s.unsupported.join(QStringLiteral(", ")));
    }
    if (!s.notFound.isEmpty()) {
        parts << tr("見つからないファイル %1 件").arg(s.notFound.size());
    }
    if (parts.isEmpty()) {
        parts << tr("読み込める素材がありませんでした");
    }
    emit statusMessage(parts.join(QStringLiteral("　/　")), s.queued > 0 ? 0 : 6000);
}

void AppSession::removeAssets(const std::vector<model::AssetId>& ids)
{
    int blocked = 0;
    for (const auto& id : ids) {
        if (model::isAssetUsed(m_project, id)) {
            ++blocked;
            continue;
        }
        library().remove(id);
        m_waveforms->remove(id);
    }
    if (blocked > 0) {
        emit statusMessage(tr("タイムラインで使用中の素材 %1 件は削除できません（先にクリップを削除してください）").arg(blocked),
                           6000);
    }
}

void AppSession::newProject()
{
    m_project.reset();
    m_projectPath.clear();
    afterProjectReplaced();
    emit statusMessage(tr("新しいプロジェクトを作成しました"), 3000);
}

QString AppSession::openProject(const QString& path)
{
    const model::LoadResult r = model::loadProjectFile(toFsPath(path));
    if (!r.data) {
        return fromUtf8(r.error);
    }
    m_project.assign(*r.data);
    m_projectPath = QFileInfo(path).absoluteFilePath();
    afterProjectReplaced();

    // Re-analyse media that is present (fresh info + thumbnails).
    for (const auto& a : library().assets()) {
        if (a.status == model::AssetStatus::Analyzing) {
            m_importer->reprobe(a.id);
        }
    }
    int missing = 0;
    for (const auto& a : library().assets()) {
        missing += a.status == model::AssetStatus::Missing ? 1 : 0;
    }
    QString msg = tr("「%1」を開きました").arg(projectName());
    if (missing > 0) {
        msg += tr("（リンク切れの素材 %1 件）").arg(missing);
    }
    if (!r.warnings.empty()) {
        msg += tr("（注意 %1 件：%2）").arg(r.warnings.size()).arg(fromUtf8(r.warnings.front()));
    }
    emit statusMessage(msg, 8000);
    return {};
}

QString AppSession::saveProject(const QString& path)
{
    // Keep the previous version of the file before overwriting it. A failed
    // backup does not stop the save; it is reported.
    const auto file = toFsPath(path);
    const std::string backupError =
        model::backupBeforeSave(file, model::backupFolderFor(file), m_backupCount, std::chrono::system_clock::now());
    const std::string err = model::saveProjectFile(m_project, file);
    if (!err.empty()) {
        return fromUtf8(err);
    }
    m_projectPath = QFileInfo(path).absoluteFilePath();
    m_history.markClean();
    if (!backupError.empty()) {
        emit statusMessage(tr("保存しました（バックアップは作れませんでした：%1）").arg(fromUtf8(backupError)), 8000);
    } else {
        emit statusMessage(tr("保存しました：%1").arg(m_projectPath), 4000);
    }
    return {};
}

QString AppSession::openRecovered(const QString& autosaveFile, const QString& originalPath)
{
    if (const QString err = openProject(autosaveFile); !err.isEmpty()) {
        return err;
    }
    m_projectPath = originalPath.isEmpty() ? QString() : QFileInfo(originalPath).absoluteFilePath();
    m_history.markDirty(); // not saved anywhere yet: closing asks to save
    emit historyChanged();
    emit statusMessage(tr("自動保存から復元しました。保存するまでは元のファイルは変わっていません"), 0);
    return {};
}

QString AppSession::projectName() const
{
    return m_projectPath.isEmpty() ? tr("無題") : QFileInfo(m_projectPath).completeBaseName();
}

void AppSession::afterProjectReplaced()
{
    m_thumbnails->clear();
    m_waveforms->clear();
    m_history.clear();
    emit projectReplaced();
    emit settingsChanged();
    emit timelineChanged();
    emit historyChanged();
}

void AppSession::setRenderSettings(const RenderSettings& settings)
{
    if (settings == m_renderSettings) {
        return;
    }
    m_renderSettings = settings;
    emit renderSettingsChanged();
}

} // namespace destiny::ui
