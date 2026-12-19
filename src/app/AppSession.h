#pragma once

// Qt 6.4's moc cannot parse the C++20 standard headers pulled in by the
// engine; moc only needs type names, so it skips these includes.
#ifndef Q_MOC_RUN
#include "destiny/model/History.h"
#include "destiny/model/Project.h"
#include "destiny/model/TimelineEdit.h"
#endif

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <string>

namespace destiny::ui {

class MediaImportController;
class MediaLibraryModel;
class ThumbnailCache;
class WaveformCache;
class TimelineController;
class PlaybackController;

/// The editing session behind the UI: the open Project, its undo History and
/// the UI-side services that operate on it. Panels receive it through
/// PanelContext. All engine data is mutated on the UI thread only.
class AppSession final : public QObject {
    Q_OBJECT

public:
    explicit AppSession(QObject* parent = nullptr);
    ~AppSession() override;

    // ---- access -------------------------------------------------------------
    [[nodiscard]] model::Project& project() noexcept { return m_project; }
    [[nodiscard]] model::MediaLibrary& library() noexcept { return m_project.assets(); }
    [[nodiscard]] const model::Timeline& timeline() const noexcept { return m_project.mainScene().timeline; }
    [[nodiscard]] const FrameRate& frameRate() const noexcept { return m_project.settings.frameRate; }
    [[nodiscard]] model::History& history() noexcept { return m_history; }
    [[nodiscard]] ThumbnailCache& thumbnails() noexcept { return *m_thumbnails; }
    [[nodiscard]] WaveformCache& waveforms() noexcept { return *m_waveforms; }
    [[nodiscard]] MediaImportController& importer() noexcept { return *m_importer; }
    [[nodiscard]] MediaLibraryModel& libraryModel() noexcept { return *m_libraryModel; }
    [[nodiscard]] TimelineController& timelineController() noexcept { return *m_timeline; }
    [[nodiscard]] PlaybackController& playback() noexcept { return *m_playback; }
    [[nodiscard]] model::EditContext editContext() const;

    // ---- editing --------------------------------------------------------------
    /// Runs `fn` on a copy of the main timeline. On success the change becomes
    /// one undo step labelled `label`; on failure nothing changes and the
    /// error is shown on the status bar. Edits with the same non-empty
    /// mergeKey in a row are merged into one undo step.
    model::EditResult editTimeline(const QString& label,
                                   const std::function<model::EditResult(model::Timeline&)>& fn,
                                   const std::string& mergeKey = {});
    void undo();
    void redo();

    /// Changes resolution / frame rate / sample rate as one undo step.
    /// The frame rate can only change while the timeline is empty, because
    /// clip positions are stored in frames. Returns an error message or empty.
    QString changeSettings(const model::RenderSettings& settings);

    /// Imports files/folders and reports the outcome on the status bar.
    void importPaths(const QStringList& paths);
    /// Removes assets from the library unless clips still use them.
    void removeAssets(const std::vector<model::AssetId>& ids);

    // ---- project file ----------------------------------------------------------
    void newProject();
    /// Returns an error message, or empty on success.
    QString openProject(const QString& path);
    QString saveProject(const QString& path);
    [[nodiscard]] QString projectPath() const { return m_projectPath; }
    [[nodiscard]] QString projectName() const;
    [[nodiscard]] bool isModified() const noexcept { return !m_history.isClean(); }

    /// Generations of backups kept when saving over an existing file (0 = off).
    void setBackupCount(int count) { m_backupCount = count; }

    /// How the preview draws (from the preferences).
    struct RenderSettings {
        enum class Quality { Full, DraftWhilePlaying, Draft };
        Quality previewQuality = Quality::DraftWhilePlaying; ///< heavy effects lighter (never for export)
        std::size_t effectCacheBytes = 256u * 1024u * 1024u; ///< preview effect results kept (0 = off)
        friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
    };
    [[nodiscard]] const RenderSettings& renderSettings() const noexcept { return m_renderSettings; }
    void setRenderSettings(const RenderSettings& settings);
    [[nodiscard]] int backupCount() const noexcept { return m_backupCount; }

    /// Opens an autosaved copy as the unsaved state of `originalPath` (may be
    /// empty for a project that was never saved). The project counts as
    /// modified until it is saved. Returns an error message or empty.
    QString openRecovered(const QString& autosaveFile, const QString& originalPath);

signals:
    /// Short user-facing message for the status bar (timeoutMs 0 = sticky).
    void statusMessage(const QString& text, int timeoutMs);
    /// The main timeline changed (edit, undo, redo, load).
    void timelineChanged();
    /// Undo/redo availability, modified flag or file path changed.
    void historyChanged();
    /// A different project was loaded or created.
    void projectReplaced();
    /// Resolution / frame rate changed (also on undo/redo and load).
    void settingsChanged();
    /// Preview quality or cache size changed (preferences).
    void renderSettingsChanged();

private:
    void afterProjectReplaced();

    // Declaration order = construction order; destruction is reversed, so the
    // importer (worker threads) goes first and the project last.
    model::Project m_project;
    model::History m_history;
    QString m_projectPath;
    int m_backupCount = 5;
    RenderSettings m_renderSettings;
    std::unique_ptr<ThumbnailCache> m_thumbnails;
    std::unique_ptr<WaveformCache> m_waveforms;
    std::unique_ptr<MediaLibraryModel> m_libraryModel;
    std::unique_ptr<MediaImportController> m_importer;
    std::unique_ptr<TimelineController> m_timeline;
    std::unique_ptr<PlaybackController> m_playback;
};

} // namespace destiny::ui
