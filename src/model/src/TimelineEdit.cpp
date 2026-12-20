#include "destiny/model/TimelineEdit.h"

#include "destiny/model/Animate.h"
#include "EditDetail.h"

#include "destiny/core/MulDiv.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace destiny::model {

namespace {

using IdSet = std::unordered_set<ClipId>;

IdSet toSet(const std::vector<ClipId>& ids)
{
    return IdSet(ids.begin(), ids.end());
}

void sortClips(Track& t)
{
    std::sort(t.clips.begin(), t.clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; });
}

/// First problem on a single track, or empty.
std::string checkTrack(const Track& t)
{
    for (std::size_t i = 0; i < t.clips.size(); ++i) {
        const Clip& c = t.clips[i];
        if (c.start < 0) {
            return "クリップを 0 フレームより前に置くことはできません";
        }
        if (c.duration < 1) {
            return "クリップの長さは 1 フレーム以上必要です";
        }
        if (c.fade.inFrames < 0 || c.fade.outFrames < 0 || c.fade.inFrames + c.fade.outFrames > c.duration) {
            return "フェードの長さが不正です";
        }
        if (trackKindFor(c.kind) != t.kind) {
            return "このトラックには配置できない種類のクリップです";
        }
        if (i > 0 && t.clips[i - 1].end() > c.start) {
            return "「" + t.name + "」で他のクリップと重なります";
        }
    }
    return {};
}

EditResult checkTracks(const Timeline& tl, const std::set<std::size_t>& touched)
{
    for (std::size_t i : touched) {
        if (auto err = checkTrack(tl.tracks[i]); !err.empty()) {
            return EditResult::failure(err);
        }
    }
    return EditResult::success();
}

EditResult lockedError(const Track& t)
{
    return EditResult::failure("「" + t.name + "」はロックされています");
}

std::optional<Time> framesToTime(std::int64_t frames, const FrameRate& rate)
{
    return frameToTime(frames, rate);
}

/// Frames of source media available from `sourceIn` to the end, if limited.
std::optional<std::int64_t> availableFrames(const Clip& c, const EditContext& ctx)
{
    if (!hasSourceLength(c.kind) || !c.asset || !ctx.assetDuration) {
        return std::nullopt;
    }
    const auto total = ctx.assetDuration(*c.asset);
    if (!total) {
        return std::nullopt;
    }
    const auto remaining = total->checkedSub(c.sourceIn);
    if (!remaining || remaining->ticks() <= 0) {
        return 0;
    }
    return framesForDuration(*remaining, ctx.frameRate);
}

EditResult checkSourceLength(const Clip& c, const EditContext& ctx)
{
    if (c.sourceIn.ticks() < 0) {
        return EditResult::failure("素材の先頭より前には伸ばせません");
    }
    if (const auto avail = availableFrames(c, ctx); avail && c.duration > *avail) {
        return EditResult::failure("素材の長さを超えて伸ばすことはできません");
    }
    return EditResult::success();
}

/// Shortens fades that no longer fit after the clip got shorter.
void clampFades(Clip& c)
{
    c.fade.inFrames = std::clamp<std::int64_t>(c.fade.inFrames, 0, c.duration);
    c.fade.outFrames = std::clamp<std::int64_t>(c.fade.outFrames, 0, c.duration - c.fade.inFrames);
    if (c.transitionIn) { // a shortened clip keeps its シーンチェンジ, at most as long as the clip
        c.transitionIn->duration = std::clamp<std::int64_t>(c.transitionIn->duration, 1, c.duration);
    }
}

/// Replaces link ids that only one clip carries (its partner is gone).
void normalizeLinks(Timeline& tl)
{
    std::unordered_map<LinkId, int> counts;
    for (const auto& t : tl.tracks) {
        for (const auto& c : t.clips) {
            if (c.link) {
                ++counts[*c.link];
            }
        }
    }
    for (auto& t : tl.tracks) {
        for (auto& c : t.clips) {
            if (c.link && counts[*c.link] < 2) {
                c.link.reset();
            }
        }
    }
}

/// Indices of tracks of `kind`, top to bottom.
std::vector<std::size_t> tracksOfKind(const Timeline& tl, TrackKind kind)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        if (tl.tracks[i].kind == kind) {
            out.push_back(i);
        }
    }
    return out;
}

} // namespace

namespace edit {

EditResult insertClip(Timeline& tl, const TrackId& trackId, Clip clip, const EditContext& ctx)
{
    const auto ti = tl.trackIndex(trackId);
    if (!ti) {
        return EditResult::failure("トラックが見つかりません");
    }
    if (tl.tracks[*ti].locked) {
        return lockedError(tl.tracks[*ti]);
    }
    if (clip.id.isNull()) {
        clip.id = Uuid::generate();
    }
    if (tl.locate(clip.id)) {
        return EditResult::failure("同じIDのクリップが既にあります");
    }
    if (auto r = checkSourceLength(clip, ctx); !r) {
        return r;
    }
    Timeline next = tl;
    next.tracks[*ti].clips.push_back(std::move(clip));
    sortClips(next.tracks[*ti]);
    if (auto r = checkTracks(next, {*ti}); !r) {
        return r;
    }
    tl = std::move(next);
    return EditResult::success();
}

EditResult moveClips(Timeline& tl, const std::vector<ClipId>& ids, std::int64_t deltaFrames, int trackDelta,
                     TrackKind trackKind)
{
    if (ids.empty() || (deltaFrames == 0 && trackDelta == 0)) {
        return EditResult::success();
    }
    const IdSet moving = toSet(ids);
    const auto kindTracks = tracksOfKind(tl, trackKind);

    Timeline next = tl;
    std::vector<std::pair<std::size_t, Clip>> lifted; // (target track, clip)
    std::set<std::size_t> touched;

    for (std::size_t t = 0; t < tl.tracks.size(); ++t) {
        auto& clips = next.tracks[t].clips;
        for (auto it = clips.begin(); it != clips.end();) {
            if (!moving.count(it->id)) {
                ++it;
                continue;
            }
            if (tl.tracks[t].locked) {
                return lockedError(tl.tracks[t]);
            }
            std::size_t target = t;
            if (trackDelta != 0 && tl.tracks[t].kind == trackKind) {
                const auto pos = std::find(kindTracks.begin(), kindTracks.end(), t) - kindTracks.begin();
                const auto newPos = pos + trackDelta;
                if (newPos < 0 || newPos >= static_cast<std::ptrdiff_t>(kindTracks.size())) {
                    return EditResult::failure("移動先のトラックがありません");
                }
                target = kindTracks[static_cast<std::size_t>(newPos)];
                if (tl.tracks[target].locked) {
                    return lockedError(tl.tracks[target]);
                }
            }
            Clip c = *it;
            c.start += deltaFrames;
            lifted.emplace_back(target, std::move(c));
            touched.insert(t);
            touched.insert(target);
            it = clips.erase(it);
        }
    }
    if (lifted.size() != moving.size()) {
        return EditResult::failure("クリップが見つかりません");
    }
    for (auto& [target, clip] : lifted) {
        next.tracks[target].clips.push_back(std::move(clip));
    }
    for (std::size_t t : touched) {
        sortClips(next.tracks[t]);
    }
    if (auto r = checkTracks(next, touched); !r) {
        return r;
    }
    tl = std::move(next);
    return EditResult::success();
}

EditResult trimStart(Timeline& tl, const ClipId& id, std::int64_t newStart, const EditContext& ctx)
{
    const auto loc = tl.locate(id);
    if (!loc) {
        return EditResult::failure("クリップが見つかりません");
    }
    if (tl.tracks[loc->track].locked) {
        return lockedError(tl.tracks[loc->track]);
    }
    Timeline next = tl;
    Clip& c = next.tracks[loc->track].clips[loc->index];
    if (newStart >= c.end()) {
        return EditResult::failure("クリップの長さは 1 フレーム以上必要です");
    }
    const std::int64_t shift = newStart - c.start;
    if (shift == 0) {
        return EditResult::success();
    }
    if (hasSourceLength(c.kind)) {
        const auto offset = framesToTime(shift, ctx.frameRate);
        const auto in = offset ? c.sourceIn.checkedAdd(*offset) : std::nullopt;
        if (!in) {
            return EditResult::failure("時間の計算がオーバーフローしました");
        }
        c.sourceIn = *in;
    }
    c.duration = c.end() - newStart;
    c.start = newStart;
    shiftKeyframes(c, -shift); // keyframes stay with the content
    clampFades(c);
    if (auto r = checkSourceLength(c, ctx); !r) {
        return r;
    }
    sortClips(next.tracks[loc->track]);
    if (auto r = checkTracks(next, {loc->track}); !r) {
        return r;
    }
    tl = std::move(next);
    return EditResult::success();
}

EditResult trimEnd(Timeline& tl, const ClipId& id, std::int64_t newEnd, const EditContext& ctx)
{
    const auto loc = tl.locate(id);
    if (!loc) {
        return EditResult::failure("クリップが見つかりません");
    }
    if (tl.tracks[loc->track].locked) {
        return lockedError(tl.tracks[loc->track]);
    }
    Timeline next = tl;
    Clip& c = next.tracks[loc->track].clips[loc->index];
    if (newEnd <= c.start) {
        return EditResult::failure("クリップの長さは 1 フレーム以上必要です");
    }
    c.duration = newEnd - c.start;
    clampFades(c);
    if (auto r = checkSourceLength(c, ctx); !r) {
        return r;
    }
    if (auto r = checkTracks(next, {loc->track}); !r) {
        return r;
    }
    tl = std::move(next);
    return EditResult::success();
}

EditResult splitClips(Timeline& tl, const std::vector<ClipId>& ids, std::int64_t frame, const EditContext& ctx,
                      std::vector<ClipId>* created)
{
    const IdSet wanted = toSet(ids);
    Timeline next = tl;
    std::unordered_map<LinkId, LinkId> newLinks; // left link -> right link
    std::vector<ClipId> made;
    std::set<std::size_t> touched;

    for (std::size_t t = 0; t < next.tracks.size(); ++t) {
        Track& track = next.tracks[t];
        std::vector<Clip> rights;
        for (Clip& c : track.clips) {
            if (!wanted.count(c.id) || frame <= c.start || frame >= c.end()) {
                continue;
            }
            if (track.locked) {
                return lockedError(track);
            }
            Clip right = c;
            right.id = Uuid::generate();
            right.start = frame;
            right.duration = c.end() - frame;
            right.transitionIn.reset(); // the cut inside a clip has no シーンチェンジ
            shiftKeyframes(right, -(frame - c.start));
            if (hasSourceLength(c.kind)) {
                const auto offset = framesToTime(frame - c.start, ctx.frameRate);
                const auto in = offset ? c.sourceIn.checkedAdd(*offset) : std::nullopt;
                if (!in) {
                    return EditResult::failure("時間の計算がオーバーフローしました");
                }
                right.sourceIn = *in;
            }
            if (c.link) {
                auto [it, inserted] = newLinks.try_emplace(*c.link, Uuid::generate());
                right.link = it->second;
            }
            c.duration = frame - c.start;
            // The fade-in stays on the left part, the fade-out moves to the right part.
            c.fade.outFrames = 0;
            right.fade.inFrames = 0;
            clampFades(c);
            clampFades(right);
            made.push_back(right.id);
            rights.push_back(std::move(right));
        }
        if (!rights.empty()) {
            for (auto& r : rights) {
                track.clips.push_back(std::move(r));
            }
            sortClips(track);
            touched.insert(t);
        }
    }
    if (made.empty()) {
        return EditResult::failure("再生ヘッドの位置にある選択クリップがありません");
    }
    normalizeLinks(next);
    if (auto r = checkTracks(next, touched); !r) {
        return r;
    }
    tl = std::move(next);
    if (created) {
        *created = std::move(made);
    }
    return EditResult::success();
}

EditResult deleteClips(Timeline& tl, const std::vector<ClipId>& ids)
{
    const IdSet doomed = toSet(ids);
    Timeline next = tl;
    std::size_t removed = 0;
    for (auto& track : next.tracks) {
        const auto before = track.clips.size();
        const bool hit = std::any_of(track.clips.begin(), track.clips.end(),
                                     [&](const Clip& c) { return doomed.count(c.id) > 0; });
        if (hit && track.locked) {
            return lockedError(track);
        }
        std::erase_if(track.clips, [&](const Clip& c) { return doomed.count(c.id) > 0; });
        removed += before - track.clips.size();
    }
    if (removed == 0) {
        return EditResult::failure("削除するクリップがありません");
    }
    normalizeLinks(next);
    tl = std::move(next);
    return EditResult::success();
}

EditResult pasteClips(Timeline& tl, const std::vector<ClipOnTrack>& clips, std::int64_t atFrame,
                      const EditContext& ctx, std::vector<ClipId>* created)
{
    if (clips.empty()) {
        return EditResult::failure("貼り付けるクリップがありません");
    }
    std::int64_t earliest = clips.front().clip.start;
    for (const auto& c : clips) {
        earliest = std::min(earliest, c.clip.start);
    }
    const std::int64_t delta = atFrame - earliest;

    Timeline next = tl;
    std::unordered_map<LinkId, LinkId> linkMap;
    std::vector<ClipId> made;
    std::set<std::size_t> touched;
    for (const auto& item : clips) {
        const auto ti = next.trackIndex(item.track);
        if (!ti) {
            return EditResult::failure("貼り付け先のトラックがありません");
        }
        if (next.tracks[*ti].locked) {
            return lockedError(next.tracks[*ti]);
        }
        Clip c = item.clip;
        c.id = Uuid::generate();
        c.start += delta;
        if (c.link) {
            auto [it, inserted] = linkMap.try_emplace(*c.link, Uuid::generate());
            c.link = it->second;
        }
        if (auto r = checkSourceLength(c, ctx); !r) {
            return r;
        }
        made.push_back(c.id);
        next.tracks[*ti].clips.push_back(std::move(c));
        touched.insert(*ti);
    }
    for (std::size_t t : touched) {
        sortClips(next.tracks[t]);
    }
    if (auto r = checkTracks(next, touched); !r) {
        return EditResult::failure("貼り付け先に空きがありません（" + r.error + "）");
    }
    normalizeLinks(next);
    tl = std::move(next);
    if (created) {
        *created = std::move(made);
    }
    return EditResult::success();
}

namespace {

bool finite(double v)
{
    return std::isfinite(v);
}

} // namespace

/// Locates a modifiable clip or explains why not (shared with EffectEdit.cpp).
EditResult detail::modifiableClip(Timeline& tl, const ClipId& id, Clip** out)
{
    const auto loc = tl.locate(id);
    if (!loc) {
        return EditResult::failure("クリップが見つかりません");
    }
    Track& track = tl.tracks[loc->track];
    if (track.locked) {
        return lockedError(track);
    }
    *out = &track.clips[loc->index];
    return EditResult::success();
}

using detail::modifiableClip;

EditResult setTransform(Timeline& tl, const ClipId& id, const Transform& t)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトには配置の設定がありません");
    }
    if (auto err = checkTransform(t); !err.empty()) {
        return EditResult::failure(err);
    }
    c->transform = t;
    return EditResult::success();
}

std::string checkTransform(const Transform& t)
{
    for (double v : {t.x, t.y, t.z, t.rotation, t.rotationX, t.rotationY, t.anchorX, t.anchorY, t.anchorZ}) {
        if (!finite(v) || std::abs(v) > 1e6) {
            return "数値が範囲外です";
        }
    }
    for (double s : {t.scaleX, t.scaleY, t.scaleZ}) {
        if (!finite(s) || s <= 0.0 || s > 100.0) {
            return "拡大率は 0% より大きく 10000% 以下にしてください";
        }
    }
    if (!(t.opacity >= 0.0 && t.opacity <= 1.0)) {
        return "透明度は 0〜100% で指定してください";
    }
    return {};
}

EditResult setRenderMode(Timeline& tl, const ClipId& id, RenderMode mode)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトには描画方式の設定がありません");
    }
    c->renderMode = mode;
    return EditResult::success();
}

EditResult setTrackMatte(Timeline& tl, const ClipId& id, TrackMatte matte, bool keepSource)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトにはトラックマットの設定がありません");
    }
    c->trackMatte = matte;
    c->matteKeepSource = keepSource;
    return EditResult::success();
}

bool wouldCycle(const Timeline& tl, const ClipId& id, const ClipId& candidate)
{
    // Walk up from the candidate: reaching `id` means a loop.
    std::optional<ClipId> at = candidate;
    for (int depth = 0; at && depth < 1000; ++depth) {
        if (*at == id) {
            return true;
        }
        const Clip* c = tl.findClip(*at);
        at = c ? c->parent : std::nullopt;
    }
    return at.has_value(); // an existing loop (defensive)
}

EditResult setParent(Timeline& tl, const ClipId& id, std::optional<ClipId> parent)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトには親を設定できません");
    }
    if (parent) {
        const Clip* p = tl.findClip(*parent);
        if (!p || !isVisual(p->kind)) {
            return EditResult::failure("親にできるのは配置を持つオブジェクトだけです");
        }
        if (wouldCycle(tl, id, *parent)) {
            return EditResult::failure("自分自身や自分の子孫は親にできません");
        }
    }
    c->parent = parent;
    return EditResult::success();
}

EditResult setPathFollow(Timeline& tl, const ClipId& id, const PathFollow& follow)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトはパスに沿って移動できません");
    }
    if (follow.path) {
        const Clip* p = tl.findClip(*follow.path);
        if (!p || !p->generator || p->generator->type != effect_type::kShape) {
            return EditResult::failure("パスにできるのはシェイプのオブジェクトだけです");
        }
        if (*follow.path == id) {
            return EditResult::failure("自分自身のパスには沿えません");
        }
    }
    if (!(follow.progress >= 0.0 && follow.progress <= 100.0)) {
        return EditResult::failure("進み具合は 0〜100% です");
    }
    c->pathFollow = follow;
    return EditResult::success();
}

EditResult setExpression(Timeline& tl, const ClipId& id, const std::string& path, const std::string& code)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!animatableInfo(*c, path)) {
        return EditResult::failure("この値にはエクスプレッションを設定できません");
    }
    if (code.size() > 64 * 1024) {
        return EditResult::failure("エクスプレッションが長すぎます");
    }
    const bool blank = code.find_first_not_of(" \t\r\n") == std::string::npos;
    if (blank) {
        c->expressions.erase(path);
    } else {
        c->expressions[path] = code;
    }
    return EditResult::success();
}

namespace {

std::string checkMotionTrack(const Clip& /*c*/, const MotionTrack& t)
{
    if (t.id.isNull()) {
        return "トラックの ID が空です";
    }
    if (t.patternSize < 4 || t.patternSize > 1000 || t.searchSize < 4 || t.searchSize > 2000) {
        return "パターン・探索範囲の大きさが範囲外です";
    }
    for (const auto& [f, p] : t.points) {
        // Frames outside the clip are kept (trimming back reveals them).
        if (std::abs(f) > 1'000'000'000 || !std::isfinite(p.x) || !std::isfinite(p.y) || !(p.confidence >= 0.0) ||
            p.confidence > 1.0 || std::abs(p.x) > 1e6 || std::abs(p.y) > 1e6) {
            return "追跡の点が不正です";
        }
    }
    return {};
}

} // namespace

std::string checkMotionTrackForLoad(const Clip& c, const MotionTrack& t)
{
    return checkMotionTrack(c, t);
}

EditResult setMotionTrack(Timeline& tl, const ClipId& clip, const MotionTrack& track)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, clip, &c); !r) {
        return r;
    }
    if (c->kind != ClipKind::Video) {
        return EditResult::failure("モーショントラッキングは動画のオブジェクトだけです");
    }
    if (auto err = checkMotionTrack(*c, track); !err.empty()) {
        return EditResult::failure(err);
    }
    for (MotionTrack& t : c->motionTracks) {
        if (t.id == track.id) {
            t = track;
            return EditResult::success();
        }
    }
    if (c->motionTracks.size() >= 64) {
        return EditResult::failure("トラックは 1 つのオブジェクトに 64 個までです");
    }
    c->motionTracks.push_back(track);
    return EditResult::success();
}

EditResult removeMotionTrack(Timeline& tl, const ClipId& clip, const Uuid& track)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, clip, &c); !r) {
        return r;
    }
    const auto before = c->motionTracks.size();
    std::erase_if(c->motionTracks, [&](const MotionTrack& t) { return t.id == track; });
    if (before == c->motionTracks.size()) {
        return EditResult::failure("トラックが見つかりません");
    }
    return EditResult::success();
}

Clip makeNullClip(std::int64_t duration)
{
    Clip c;
    c.id = Uuid::generate();
    c.kind = ClipKind::Null;
    c.name = "Nullオブジェクト";
    c.duration = std::max<std::int64_t>(1, duration);
    return c;
}

EditResult setBlendMode(Timeline& tl, const ClipId& id, BlendMode mode)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトには合成モードの設定がありません");
    }
    c->blendMode = mode;
    return EditResult::success();
}

std::string checkCamera(const CameraSettings& c)
{
    for (double v : {c.x, c.y, c.z, c.rotationX, c.rotationY, c.rotationZ, c.targetX, c.targetY, c.targetZ}) {
        if (!finite(v) || std::abs(v) > 1e6) {
            return "数値が範囲外です";
        }
    }
    if (!finite(c.focalLength) || c.focalLength < kMinFocalLength || c.focalLength > kMaxFocalLength) {
        return "焦点距離は 1〜100000 px で指定してください";
    }
    if (!finite(c.zoom) || c.zoom < kMinCameraZoom || c.zoom > kMaxCameraZoom) {
        return "ズームは 1%〜10000% で指定してください";
    }
    if (c.targetLayers < 0 || c.targetLayers > kMaxCameraTargetLayers) {
        return "対象レイヤー数は 0〜1000 で指定してください";
    }
    return {};
}

EditResult setCameraExcluded(Timeline& tl, const ClipId& id, bool excluded)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (!isVisual(c->kind)) {
        return EditResult::failure("このオブジェクトはカメラで撮影されません");
    }
    c->cameraExcluded = excluded;
    return EditResult::success();
}

EditResult setCamera(Timeline& tl, const ClipId& id, const CameraSettings& camera)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (c->kind != ClipKind::Camera) {
        return EditResult::failure("カメラ制御のオブジェクトではありません");
    }
    if (auto err = checkCamera(camera); !err.empty()) {
        return EditResult::failure(err);
    }
    c->camera = camera;
    return EditResult::success();
}

EditResult setFade(Timeline& tl, const ClipId& id, const Fade& fade)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (fade.inFrames < 0 || fade.outFrames < 0) {
        return EditResult::failure("フェードの長さは 0 以上にしてください");
    }
    if (fade.inFrames + fade.outFrames > c->duration) {
        return EditResult::failure("フェードイン・アウトの合計がクリップの長さを超えています");
    }
    c->fade = fade;
    return EditResult::success();
}

EditResult setText(Timeline& tl, const ClipId& id, const std::string& text, const TextStyle& s)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (c->kind != ClipKind::Text) {
        return EditResult::failure("テキストクリップではありません");
    }
    const bool ok = finite(s.fontSize) && s.fontSize > 0.0 && s.fontSize <= 2000.0 && finite(s.lineSpacing) &&
                    s.lineSpacing >= 0.1 && s.lineSpacing <= 10.0 && finite(s.letterSpacing) &&
                    std::abs(s.letterSpacing) <= 1000.0 && finite(s.outlineWidth) && s.outlineWidth >= 0.0 &&
                    s.outlineWidth <= 200.0 && finite(s.shadowOffsetX) && finite(s.shadowOffsetY) &&
                    std::abs(s.shadowOffsetX) <= 1000.0 && std::abs(s.shadowOffsetY) <= 1000.0 &&
                    finite(s.shadowBlur) && s.shadowBlur >= 0.0 && s.shadowBlur <= 200.0 &&
                    finite(s.backgroundPadding) && s.backgroundPadding >= 0.0 && s.backgroundPadding <= 1000.0;
    if (!ok) {
        return EditResult::failure("テキストの設定値が範囲外です");
    }
    c->text = text;
    c->textStyle = s;
    return EditResult::success();
}

EditResult setVolume(Timeline& tl, const ClipId& id, double volume)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    if (c->kind != ClipKind::Audio) {
        return EditResult::failure("音声クリップではありません");
    }
    if (!(finite(volume) && volume >= 0.0 && volume <= 4.0)) {
        return EditResult::failure("音量は 0〜400% で指定してください");
    }
    c->volume = volume;
    return EditResult::success();
}

EditResult setClipEnabled(Timeline& tl, const ClipId& id, bool enabled)
{
    Clip* c = nullptr;
    if (auto r = modifiableClip(tl, id, &c); !r) {
        return r;
    }
    c->enabled = enabled;
    return EditResult::success();
}

EditResult addTrack(Timeline& tl, TrackKind kind, std::size_t index, std::string name, TrackId* created)
{
    Track t = makeTrack(kind, std::move(name));
    if (created) {
        *created = t.id;
    }
    index = std::min(index, tl.tracks.size());
    tl.tracks.insert(tl.tracks.begin() + static_cast<std::ptrdiff_t>(index), std::move(t));
    return EditResult::success();
}

EditResult removeTrack(Timeline& tl, const TrackId& id)
{
    const auto ti = tl.trackIndex(id);
    if (!ti) {
        return EditResult::failure("トラックが見つかりません");
    }
    const Track& t = tl.tracks[*ti];
    if (t.locked) {
        return lockedError(t);
    }
    if (tracksOfKind(tl, t.kind).size() <= 1) {
        return EditResult::failure(t.kind == TrackKind::Video ? "映像トラックは最低 1 つ必要です"
                                                               : "音声トラックは最低 1 つ必要です");
    }
    Timeline next = tl;
    next.tracks.erase(next.tracks.begin() + static_cast<std::ptrdiff_t>(*ti));
    normalizeLinks(next);
    tl = std::move(next);
    return EditResult::success();
}

EditResult renameTrack(Timeline& tl, const TrackId& id, std::string name)
{
    Track* t = tl.findTrack(id);
    if (!t) {
        return EditResult::failure("トラックが見つかりません");
    }
    if (name.empty()) {
        return EditResult::failure("トラック名を入力してください");
    }
    t->name = std::move(name);
    return EditResult::success();
}

EditResult setTrackLocked(Timeline& tl, const TrackId& id, bool locked)
{
    Track* t = tl.findTrack(id);
    if (!t) {
        return EditResult::failure("トラックが見つかりません");
    }
    t->locked = locked;
    return EditResult::success();
}

EditResult setTrackVisible(Timeline& tl, const TrackId& id, bool visible)
{
    Track* t = tl.findTrack(id);
    if (!t) {
        return EditResult::failure("トラックが見つかりません");
    }
    t->visible = visible;
    return EditResult::success();
}

EditResult setTrackMuted(Timeline& tl, const TrackId& id, bool muted)
{
    Track* t = tl.findTrack(id);
    if (!t) {
        return EditResult::failure("トラックが見つかりません");
    }
    t->muted = muted;
    return EditResult::success();
}

EditResult setTrackVolume(Timeline& tl, const TrackId& id, double volume)
{
    Track* t = tl.findTrack(id);
    if (!t) {
        return EditResult::failure("トラックが見つかりません");
    }
    if (t->kind != TrackKind::Audio) {
        return EditResult::failure("音声トラックではありません");
    }
    if (!(std::isfinite(volume) && volume >= 0.0 && volume <= 4.0)) {
        return EditResult::failure("音量は 0〜400% で指定してください");
    }
    t->volume = volume;
    return EditResult::success();
}

} // namespace edit

std::vector<ClipId> withLinkedClips(const Timeline& tl, const std::vector<ClipId>& ids)
{
    std::unordered_set<LinkId> links;
    IdSet result = toSet(ids);
    for (const auto& id : ids) {
        if (const Clip* c = tl.findClip(id); c && c->link) {
            links.insert(*c->link);
        }
    }
    std::vector<ClipId> out(ids.begin(), ids.end());
    for (const auto& t : tl.tracks) {
        for (const auto& c : t.clips) {
            if (c.link && links.count(*c.link) && result.insert(c.id).second) {
                out.push_back(c.id);
            }
        }
    }
    return out;
}

std::vector<ClipOnTrack> copyClips(const Timeline& tl, const std::vector<ClipId>& ids)
{
    const IdSet wanted = toSet(ids);
    std::vector<ClipOnTrack> out;
    for (const auto& t : tl.tracks) {
        for (const auto& c : t.clips) {
            if (wanted.count(c.id)) {
                out.push_back({c, t.id});
            }
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const ClipOnTrack& a, const ClipOnTrack& b) { return a.clip.start < b.clip.start; });
    return out;
}

std::int64_t framesForDuration(Time duration, const FrameRate& rate)
{
    // ceil(ticks * num / (TPS * den))
    const auto divisor = mulDiv(Time::kTicksPerSecond, rate.den(), 1, Rounding::Floor);
    if (!divisor) {
        return 1;
    }
    const auto frames = mulDiv(duration.ticks(), rate.num(), *divisor, Rounding::Ceil);
    return std::max<std::int64_t>(1, frames.value_or(1));
}

std::optional<Clip> makeClipForAsset(const MediaAsset& asset, ClipKind kind, std::int64_t start,
                                     const FrameRate& rate, std::int64_t stillFrames)
{
    if (!asset.info || asset.status == AssetStatus::Analyzing) {
        return std::nullopt;
    }
    Clip c;
    c.id = Uuid::generate();
    c.kind = kind;
    c.name = asset.displayName();
    c.asset = asset.id;
    c.start = start;
    if (hasSourceLength(kind)) {
        if (!asset.info->duration) {
            return std::nullopt;
        }
        c.duration = framesForDuration(*asset.info->duration, rate);
    } else {
        c.duration = std::max<std::int64_t>(1, stillFrames);
    }
    return c;
}

std::vector<std::int64_t> snapPoints(const Timeline& tl, const std::vector<ClipId>& excluded, std::int64_t playhead)
{
    const IdSet skip = toSet(excluded);
    std::vector<std::int64_t> pts{0, playhead};
    for (const auto& t : tl.tracks) {
        for (const auto& c : t.clips) {
            if (!skip.count(c.id)) {
                pts.push_back(c.start);
                pts.push_back(c.end());
            }
        }
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    return pts;
}

std::int64_t snapFrame(std::int64_t frame, const std::vector<std::int64_t>& points, std::int64_t threshold)
{
    std::int64_t best = frame;
    std::int64_t bestDist = threshold + 1;
    for (const auto p : points) {
        const std::int64_t d = p > frame ? p - frame : frame - p;
        if (d < bestDist) {
            bestDist = d;
            best = p;
        }
    }
    return bestDist <= threshold ? best : frame;
}

double fadeFactor(const Clip& clip, std::int64_t frame)
{
    double f = 1.0;
    const std::int64_t pos = frame - clip.start;
    if (clip.fade.inFrames > 0 && pos < clip.fade.inFrames) {
        f = std::min(f, static_cast<double>(std::max<std::int64_t>(0, pos)) / static_cast<double>(clip.fade.inFrames));
    }
    const std::int64_t fromEnd = clip.end() - 1 - frame;
    if (clip.fade.outFrames > 0 && fromEnd < clip.fade.outFrames) {
        f = std::min(f, static_cast<double>(std::max<std::int64_t>(0, fromEnd)) /
                            static_cast<double>(clip.fade.outFrames));
    }
    return f;
}

EditResult validateTimeline(const Timeline& tl)
{
    std::unordered_set<Uuid> ids;
    for (const auto& t : tl.tracks) {
        if (!ids.insert(t.id).second) {
            return EditResult::failure("トラックIDが重複しています");
        }
        for (std::size_t i = 1; i < t.clips.size(); ++i) {
            if (t.clips[i - 1].start > t.clips[i].start) {
                return EditResult::failure("クリップの順序が不正です");
            }
        }
        if (auto err = checkTrack(t); !err.empty()) {
            return EditResult::failure(err);
        }
        for (const auto& c : t.clips) {
            if (c.id.isNull() || !ids.insert(c.id).second) {
                return EditResult::failure("クリップIDが重複しているか空です");
            }
            auto validKeys = [](const std::map<std::string, Animation>& m) {
                for (const auto& [path, a] : m) {
                    for (std::size_t i = 0; i < a.keys.size(); ++i) {
                        if (!std::isfinite(a.keys[i].value) || !validBezier(a.keys[i].bezier) ||
                            (i > 0 && a.keys[i - 1].frame >= a.keys[i].frame)) {
                            return false;
                        }
                    }
                }
                return true;
            };
            bool keysOk = validKeys(c.animations);
            for (const auto& e : c.effects) {
                keysOk = keysOk && validKeys(e.animations);
            }
            if (c.generator) {
                keysOk = keysOk && validKeys(c.generator->animations);
            }
            if (!keysOk) {
                return EditResult::failure("キーフレームの並びか値が不正です");
            }
            for (const MotionTrack& mt : c.motionTracks) {
                if (auto err = edit::checkMotionTrackForLoad(c, mt); !err.empty()) {
                    return EditResult::failure(err);
                }
            }
            if (c.parent && *c.parent == c.id) {
                return EditResult::failure("自分自身が親に設定されています");
            }
            if (isVisual(c.kind)) {
                if (auto err = edit::checkTransform(c.transform); !err.empty()) {
                    return EditResult::failure("配置の値が不正です：" + err);
                }
            }
            if (c.kind == ClipKind::Camera) {
                if (auto err = edit::checkCamera(c.camera); !err.empty()) {
                    return EditResult::failure("カメラ制御の値が不正です：" + err);
                }
            }
            if (c.transitionIn) {
                const Transition& tr = *c.transitionIn;
                if (!isVisual(c.kind) || c.kind == ClipKind::Null || tr.duration < 1 || tr.effect.id.isNull()) {
                    return EditResult::failure("シーンチェンジの設定が不正です");
                }
                const EffectInfo* info = findEffectInfo(tr.effect.type);
                if (info && info->target != EffectTarget::Transition) {
                    return EditResult::failure("シーンチェンジにエフェクトが設定されています");
                }
            }
            if (c.generator) {
                const EffectInfo* info = findEffectInfo(c.generator->type);
                if (c.kind != ClipKind::Custom || c.generator->id.isNull() ||
                    (info && info->target != EffectTarget::Generator)) {
                    return EditResult::failure("カスタムオブジェクトの設定が不正です");
                }
            }
            std::unordered_set<EffectId> effectIds;
            if (c.generator) {
                effectIds.insert(c.generator->id);
            }
            for (const auto& e : c.effects) {
                if (e.id.isNull() || !effectIds.insert(e.id).second) {
                    return EditResult::failure("エフェクトIDが重複しているか空です");
                }
                if (const EffectInfo* info = findEffectInfo(e.type); info && !info->appliesTo(c.kind)) {
                    return EditResult::failure("クリップに合わないエフェクトがあります");
                }
            }
        }
    }
    return EditResult::success();
}

} // namespace destiny::model
