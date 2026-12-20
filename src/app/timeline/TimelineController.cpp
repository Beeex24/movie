#include "TimelineController.h"

#include "AppSession.h"
#include "media/Paths.h"

#include <algorithm>
#include <unordered_set>

namespace destiny::ui {

using namespace destiny::model;

TimelineController::TimelineController(AppSession& session) : m_session(session) // owned by AppSession (unique_ptr), so no QObject parent
{
    connect(&session, &AppSession::timelineChanged, this, &TimelineController::pruneSelection);
    connect(&session, &AppSession::projectReplaced, this, [this] {
        m_clipboard.clear();
        m_selection.clear();
        setPlayhead(0);
        emit selectionChanged();
    });
}

// ---- selection --------------------------------------------------------------------

bool TimelineController::isSelected(const ClipId& id) const
{
    return std::find(m_selection.begin(), m_selection.end(), id) != m_selection.end();
}

void TimelineController::select(const std::vector<ClipId>& ids, SelectMode mode)
{
    const std::vector<ClipId> expanded = withLinkedClips(m_session.timeline(), ids);
    std::vector<ClipId> next;
    switch (mode) {
    case SelectMode::Replace: next = expanded; break;
    case SelectMode::Add:
        next = m_selection;
        for (const auto& id : expanded) {
            if (!isSelected(id)) {
                next.push_back(id);
            }
        }
        break;
    case SelectMode::Toggle: {
        // Toggle as a group: if the clicked clip is selected, deselect the group.
        const bool allSelected = std::all_of(expanded.begin(), expanded.end(),
                                             [this](const ClipId& id) { return isSelected(id); });
        next = m_selection;
        if (allSelected) {
            std::erase_if(next, [&](const ClipId& id) {
                return std::find(expanded.begin(), expanded.end(), id) != expanded.end();
            });
        } else {
            for (const auto& id : expanded) {
                if (!isSelected(id)) {
                    next.push_back(id);
                }
            }
        }
        break;
    }
    }
    if (next != m_selection) {
        m_selection = std::move(next);
        emit selectionChanged();
    }
}

void TimelineController::clearSelection()
{
    if (!m_selection.empty()) {
        m_selection.clear();
        emit selectionChanged();
    }
}

void TimelineController::pruneSelection()
{
    const Timeline& tl = m_session.timeline();
    const auto before = m_selection.size();
    std::erase_if(m_selection, [&](const ClipId& id) { return tl.findClip(id) == nullptr; });
    if (m_selection.size() != before) {
        emit selectionChanged();
    }
}

// ---- playhead / snapping ---------------------------------------------------------------

void TimelineController::setPlayhead(std::int64_t frame)
{
    frame = std::max<std::int64_t>(0, frame);
    if (frame != m_playhead) {
        m_playhead = frame;
        emit playheadChanged(m_playhead);
    }
}

void TimelineController::stepFrames(std::int64_t delta)
{
    setPlayhead(m_playhead + delta);
}

void TimelineController::setSnapEnabled(bool on)
{
    if (on != m_snap) {
        m_snap = on;
        emit snapChanged(on);
    }
}

// ---- placement -------------------------------------------------------------------------

std::optional<TrackId> TimelineController::trackForKind(const Timeline& tl, const TrackId& preferred,
                                                        TrackKind kind) const
{
    const auto pref = tl.trackIndex(preferred);
    if (pref && tl.tracks[*pref].kind == kind) {
        return preferred;
    }
    // Nearest track of the right kind to the preferred position.
    std::optional<std::size_t> best;
    const std::size_t origin = pref.value_or(0);
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        if (tl.tracks[i].kind != kind) {
            continue;
        }
        const auto dist = [&](std::size_t x) { return x > origin ? x - origin : origin - x; };
        if (!best || dist(i) < dist(*best)) {
            best = i;
        }
    }
    if (!best) {
        return std::nullopt;
    }
    return tl.tracks[*best].id;
}

EditResult TimelineController::buildPlacement(Timeline& tl, const std::vector<AssetId>& assets,
                                              const TrackId& preferredTrack, std::int64_t frame,
                                              std::vector<ClipId>* created) const
{
    const auto ctx = m_session.editContext();
    const MediaLibrary& lib = m_session.library();
    const std::int64_t stillFrames = framesForDuration(*Time::fromSeconds(kStillSeconds), ctx.frameRate);
    std::int64_t cursor = std::max<std::int64_t>(0, frame);
    std::vector<ClipId> made;

    for (const auto& assetId : assets) {
        const MediaAsset* asset = lib.find(assetId);
        if (!asset) {
            return EditResult::failure("素材が見つかりません");
        }
        if (asset->status == AssetStatus::Analyzing || !asset->info) {
            return EditResult::failure("「" + asset->displayName() + "」はまだ解析中です");
        }
        if (asset->status == AssetStatus::Error) {
            return EditResult::failure("「" + asset->displayName() + "」は読み込めない素材です");
        }
        const MediaInfo& info = *asset->info;
        const ClipKind mainKind = info.kind == MediaKind::Image   ? ClipKind::Image
                                  : info.kind == MediaKind::Audio ? ClipKind::Audio
                                                                  : ClipKind::Video;
        const auto mainTrack = trackForKind(tl, preferredTrack, trackKindFor(mainKind));
        if (!mainTrack) {
            return EditResult::failure("配置できるトラックがありません");
        }
        auto clip = makeClipForAsset(*asset, mainKind, cursor, ctx.frameRate, stillFrames);
        if (!clip) {
            return EditResult::failure("「" + asset->displayName() + "」の長さが分からないため配置できません");
        }
        // A video with sound gets its audio on an audio track, linked to it.
        std::optional<Clip> audio;
        std::optional<TrackId> audioTrack;
        if (mainKind == ClipKind::Video && info.audio) {
            audioTrack = trackForKind(tl, preferredTrack, TrackKind::Audio);
            if (audioTrack) {
                audio = *clip;
                audio->id = Uuid::generate();
                audio->kind = ClipKind::Audio;
                clip->link = audio->link = Uuid::generate();
            }
        }
        const std::int64_t length = clip->duration;
        made.push_back(clip->id);
        if (auto r = edit::insertClip(tl, *mainTrack, std::move(*clip), ctx); !r) {
            return r;
        }
        if (audio) {
            made.push_back(audio->id);
            if (auto r = edit::insertClip(tl, *audioTrack, std::move(*audio), ctx); !r) {
                return r;
            }
        }
        cursor += length;
    }
    if (created) {
        *created = std::move(made);
    }
    return EditResult::success();
}

EditResult TimelineController::previewPlacement(const std::vector<AssetId>& assets, const TrackId& preferredTrack,
                                                std::int64_t frame, std::vector<ClipOnTrack>* clips) const
{
    Timeline tl = m_session.timeline();
    std::vector<ClipId> created;
    EditResult r = buildPlacement(tl, assets, preferredTrack, frame, &created);
    if (r && clips) {
        *clips = copyClips(tl, created);
    }
    return r;
}

bool TimelineController::placeAssets(const std::vector<AssetId>& assets, const TrackId& preferredTrack,
                                     std::int64_t frame)
{
    std::vector<ClipId> created;
    const auto r = m_session.editTimeline(tr("クリップの配置"), [&](Timeline& tl) {
        return buildPlacement(tl, assets, preferredTrack, frame, &created);
    });
    if (r) {
        select(created);
    }
    return r.ok;
}

// ---- clip edits ----------------------------------------------------------------------------

EditResult TimelineController::previewMove(Timeline& tl, std::int64_t deltaFrames, int trackDelta,
                                           TrackKind kind) const
{
    return edit::moveClips(tl, m_selection, deltaFrames, trackDelta, kind);
}

bool TimelineController::moveSelection(std::int64_t deltaFrames, int trackDelta, TrackKind kind)
{
    if (m_selection.empty()) {
        return false;
    }
    return m_session
        .editTimeline(tr("クリップの移動"),
                      [&](Timeline& tl) { return edit::moveClips(tl, m_selection, deltaFrames, trackDelta, kind); })
        .ok;
}

EditResult TimelineController::previewTrim(Timeline& tl, const ClipId& id, bool startEdge, std::int64_t newFrame) const
{
    const Clip* clip = tl.findClip(id);
    if (!clip) {
        return EditResult::failure("クリップが見つかりません");
    }
    const std::int64_t edge = startEdge ? clip->start : clip->end();
    const auto ctx = m_session.editContext();
    // The clip itself plus linked clips whose same edge is aligned with it.
    std::vector<ClipId> targets{id};
    for (const auto& other : withLinkedClips(tl, {id})) {
        const Clip* o = tl.findClip(other);
        if (other != id && o && (startEdge ? o->start : o->end()) == edge) {
            targets.push_back(other);
        }
    }
    for (const auto& t : targets) {
        auto r = startEdge ? edit::trimStart(tl, t, newFrame, ctx) : edit::trimEnd(tl, t, newFrame, ctx);
        if (!r) {
            return r;
        }
    }
    return EditResult::success();
}

bool TimelineController::trimClip(const ClipId& id, bool startEdge, std::int64_t newFrame)
{
    return m_session
        .editTimeline(tr("クリップのトリミング"),
                      [&](Timeline& tl) { return previewTrim(tl, id, startEdge, newFrame); })
        .ok;
}

bool TimelineController::splitAtPlayhead()
{
    // Without a selection, split every clip under the playhead (AviUtl-like).
    std::vector<ClipId> targets = m_selection;
    if (targets.empty()) {
        for (const auto& t : m_session.timeline().tracks) {
            for (const auto& c : t.clips) {
                if (c.start < m_playhead && m_playhead < c.end() && !t.locked) {
                    targets.push_back(c.id);
                }
            }
        }
    }
    const auto ctx = m_session.editContext();
    return m_session
        .editTimeline(tr("クリップの分割"),
                      [&](Timeline& tl) { return edit::splitClips(tl, withLinkedClips(tl, targets), m_playhead, ctx); })
        .ok;
}

bool TimelineController::deleteSelection()
{
    if (m_selection.empty()) {
        return false;
    }
    const std::vector<ClipId> doomed = m_selection;
    return m_session.editTimeline(tr("クリップの削除"), [&](Timeline& tl) { return edit::deleteClips(tl, doomed); }).ok;
}

void TimelineController::copySelection()
{
    if (!m_selection.empty()) {
        m_clipboard = copyClips(m_session.timeline(), m_selection);
        emit m_session.statusMessage(tr("%1 個のクリップをコピーしました").arg(m_clipboard.size()), 2500);
    }
}

bool TimelineController::cutSelection()
{
    if (m_selection.empty()) {
        return false;
    }
    m_clipboard = copyClips(m_session.timeline(), m_selection);
    const std::vector<ClipId> doomed = m_selection;
    return m_session.editTimeline(tr("クリップの切り取り"), [&](Timeline& tl) { return edit::deleteClips(tl, doomed); })
        .ok;
}

bool TimelineController::paste()
{
    if (m_clipboard.empty()) {
        return false;
    }
    std::vector<ClipId> created;
    const auto ctx = m_session.editContext();
    const auto r = m_session.editTimeline(tr("クリップの貼り付け"), [&](Timeline& tl) {
        return edit::pasteClips(tl, m_clipboard, m_playhead, ctx, &created);
    });
    if (r) {
        select(created);
    }
    return r.ok;
}

bool TimelineController::addTextClip(const TrackId& track, std::int64_t frame)
{
    const auto target = trackForKind(m_session.timeline(), track, TrackKind::Video);
    if (!target) {
        return false;
    }
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Text;
    c.name = "テキスト";
    c.text = "テキスト";
    c.start = std::max<std::int64_t>(0, frame);
    c.duration = framesForDuration(*Time::fromSeconds(kStillSeconds), m_session.frameRate());
    const ClipId id = c.id;
    const auto ctx = m_session.editContext();
    const auto r = m_session.editTimeline(tr("テキストの追加"),
                                          [&](Timeline& tl) { return edit::insertClip(tl, *target, c, ctx); });
    if (r) {
        select({id});
    }
    return r.ok;
}

bool TimelineController::addCameraClip(const TrackId& track, std::int64_t frame)
{
    const auto target = trackForKind(m_session.timeline(), track, TrackKind::Video);
    if (!target) {
        return false;
    }
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Camera;
    c.name = "カメラ制御";
    c.start = std::max<std::int64_t>(0, frame);
    c.duration = framesForDuration(*Time::fromSeconds(kStillSeconds), m_session.frameRate());
    const ClipId id = c.id;
    const auto ctx = m_session.editContext();
    const auto r = m_session.editTimeline(tr("カメラ制御の追加"),
                                          [&](Timeline& tl) { return edit::insertClip(tl, *target, c, ctx); });
    if (r) {
        select({id});
    }
    return r.ok;
}

bool TimelineController::addCustomClip(const TrackId& track, std::int64_t frame, const std::string& type)
{
    const auto target = trackForKind(m_session.timeline(), track, TrackKind::Video);
    if (!target) {
        return false;
    }
    auto c = edit::makeCustomClip(type, framesForDuration(*Time::fromSeconds(kStillSeconds), m_session.frameRate()));
    if (!c) {
        return false;
    }
    c->start = std::max<std::int64_t>(0, frame);
    const ClipId id = c->id;
    const auto ctx = m_session.editContext();
    const auto r = m_session.editTimeline(tr("カスタムオブジェクトの追加"),
                                          [&](Timeline& tl) { return edit::insertClip(tl, *target, *c, ctx); });
    if (r) {
        select({id});
    }
    return r.ok;
}

bool TimelineController::addNullClip(const TrackId& track, std::int64_t frame)
{
    const auto target = trackForKind(m_session.timeline(), track, TrackKind::Video);
    if (!target) {
        return false;
    }
    Clip c = edit::makeNullClip(framesForDuration(*Time::fromSeconds(kStillSeconds), m_session.frameRate()));
    c.start = std::max<std::int64_t>(0, frame);
    const ClipId id = c.id;
    const auto ctx = m_session.editContext();
    const auto r = m_session.editTimeline(tr("Nullオブジェクトの追加"),
                                          [&](Timeline& tl) { return edit::insertClip(tl, *target, c, ctx); });
    if (r) {
        select({id});
    }
    return r.ok;
}

// ---- tracks -----------------------------------------------------------------------------------

bool TimelineController::addTrack(TrackKind kind, std::size_t index)
{
    int count = 0;
    for (const auto& t : m_session.timeline().tracks) {
        count += t.kind == kind ? 1 : 0;
    }
    const std::string name = defaultTrackName(kind, count + 1);
    return m_session
        .editTimeline(tr("トラックの追加"), [&](Timeline& tl) { return edit::addTrack(tl, kind, index, name); })
        .ok;
}

bool TimelineController::removeTrack(const TrackId& id)
{
    return m_session.editTimeline(tr("トラックの削除"), [&](Timeline& tl) { return edit::removeTrack(tl, id); }).ok;
}

bool TimelineController::renameTrack(const TrackId& id, const QString& name)
{
    const std::string n = name.trimmed().toStdString();
    return m_session.editTimeline(tr("トラック名の変更"), [&](Timeline& tl) { return edit::renameTrack(tl, id, n); })
        .ok;
}

bool TimelineController::setTrackLocked(const TrackId& id, bool locked)
{
    return m_session
        .editTimeline(locked ? tr("トラックのロック") : tr("トラックのロック解除"),
                      [&](Timeline& tl) { return edit::setTrackLocked(tl, id, locked); })
        .ok;
}

bool TimelineController::setTrackVisible(const TrackId& id, bool visible)
{
    return m_session
        .editTimeline(visible ? tr("トラックの表示") : tr("トラックの非表示"),
                      [&](Timeline& tl) { return edit::setTrackVisible(tl, id, visible); })
        .ok;
}

bool TimelineController::setTrackMuted(const TrackId& id, bool muted)
{
    return m_session
        .editTimeline(muted ? tr("トラックのミュート") : tr("トラックのミュート解除"),
                      [&](Timeline& tl) { return edit::setTrackMuted(tl, id, muted); })
        .ok;
}

} // namespace destiny::ui
