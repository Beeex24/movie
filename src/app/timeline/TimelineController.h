#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#include "destiny/model/TimelineEdit.h"
#endif

#include <QObject>
#include <QString>

#include <cstdint>
#include <vector>

namespace destiny::ui {

class AppSession;

/// Editing state that is not part of the document (selection, playhead,
/// clipboard, snapping) plus every timeline command the UI offers. Each
/// command becomes exactly one undo step through AppSession::editTimeline.
class TimelineController final : public QObject {
    Q_OBJECT

public:
    /// Default length of a still image / text object.
    static constexpr int kStillSeconds = 5;

    explicit TimelineController(AppSession& session);

    // ---- selection --------------------------------------------------------------
    enum class SelectMode { Replace, Toggle, Add };
    [[nodiscard]] const std::vector<model::ClipId>& selection() const noexcept { return m_selection; }
    [[nodiscard]] bool isSelected(const model::ClipId& id) const;
    /// Linked clips (video + its audio) are always selected together.
    void select(const std::vector<model::ClipId>& ids, SelectMode mode = SelectMode::Replace);
    void clearSelection();

    // ---- playhead ----------------------------------------------------------------
    [[nodiscard]] std::int64_t playhead() const noexcept { return m_playhead; }
    void setPlayhead(std::int64_t frame);
    void stepFrames(std::int64_t delta);

    // ---- snapping ------------------------------------------------------------------
    [[nodiscard]] bool snapEnabled() const noexcept { return m_snap; }
    void setSnapEnabled(bool on);

    // ---- commands -------------------------------------------------------------------
    /// Places assets one after another starting at `frame`. Visual assets go
    /// to video tracks and audio to audio tracks (the nearest track of the
    /// right kind to `preferredTrack`); a video with sound also gets a linked
    /// audio clip. Returns false (with a status message) if nothing was placed.
    bool placeAssets(const std::vector<model::AssetId>& assets, const model::TrackId& preferredTrack,
                     std::int64_t frame);
    /// Preview of placeAssets without changing anything: the clips that would
    /// be created (with their tracks), or an error message.
    model::EditResult previewPlacement(const std::vector<model::AssetId>& assets,
                                       const model::TrackId& preferredTrack, std::int64_t frame,
                                       std::vector<model::ClipOnTrack>* clips) const;

    bool moveSelection(std::int64_t deltaFrames, int trackDelta, model::TrackKind trackKind);
    /// Trims the clip's start or end; linked clips sharing that edge follow.
    bool trimClip(const model::ClipId& id, bool startEdge, std::int64_t newFrame);
    bool splitAtPlayhead();
    bool deleteSelection();
    void copySelection();
    bool cutSelection();
    bool paste();
    [[nodiscard]] bool hasClipboard() const noexcept { return !m_clipboard.empty(); }
    bool addTextClip(const model::TrackId& track, std::int64_t frame);
    /// A camera control object (default camera settings) on a video track.
    bool addCameraClip(const model::TrackId& track, std::int64_t frame);
    /// Adds a custom object (カスタムオブジェクト) of generator `type` at `frame`.
    bool addCustomClip(const model::TrackId& track, std::int64_t frame, const std::string& type);
    /// Nullオブジェクト: a placement that is never drawn (a parent for others).
    bool addNullClip(const model::TrackId& track, std::int64_t frame);

    bool addTrack(model::TrackKind kind, std::size_t index);
    bool removeTrack(const model::TrackId& id);
    bool renameTrack(const model::TrackId& id, const QString& name);
    bool setTrackLocked(const model::TrackId& id, bool locked);
    bool setTrackVisible(const model::TrackId& id, bool visible);
    bool setTrackMuted(const model::TrackId& id, bool muted);

    /// Pure helpers shared by the canvas for live drag previews.
    [[nodiscard]] model::EditResult previewMove(model::Timeline& tl, std::int64_t deltaFrames, int trackDelta,
                                                model::TrackKind kind) const;
    [[nodiscard]] model::EditResult previewTrim(model::Timeline& tl, const model::ClipId& id, bool startEdge,
                                                std::int64_t newFrame) const;

signals:
    void selectionChanged();
    void playheadChanged(qint64 frame);
    void snapChanged(bool on);

private:
    void pruneSelection();
    [[nodiscard]] std::optional<model::TrackId> trackForKind(const model::Timeline& tl,
                                                             const model::TrackId& preferred,
                                                             model::TrackKind kind) const;
    model::EditResult buildPlacement(model::Timeline& tl, const std::vector<model::AssetId>& assets,
                                     const model::TrackId& preferredTrack, std::int64_t frame,
                                     std::vector<model::ClipId>* created) const;

    AppSession& m_session;
    std::vector<model::ClipId> m_selection;
    std::vector<model::ClipOnTrack> m_clipboard;
    std::int64_t m_playhead = 0;
    bool m_snap = true;
};

} // namespace destiny::ui
