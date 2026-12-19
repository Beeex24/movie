#include "destiny/model/CameraTargets.h"

#include <algorithm>

namespace destiny::model {

namespace {

/// The enabled clip under `frame` on a track (clips never overlap).
const Clip* activeClip(const Track& track, std::int64_t frame)
{
    const auto it = std::find_if(track.clips.begin(), track.clips.end(),
                                 [frame](const Clip& c) { return c.start <= frame && frame < c.end(); });
    return it == track.clips.end() || !it->enabled ? nullptr : &*it;
}

} // namespace

std::vector<int> layerNumbers(const Timeline& tl)
{
    std::vector<int> out(tl.tracks.size(), 0);
    int n = 0;
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        if (tl.tracks[i].kind == TrackKind::Video) {
            out[i] = ++n;
        }
    }
    return out;
}

CameraAssignment cameraAt(const Timeline& tl, std::int64_t frame)
{
    CameraAssignment a;
    const auto layers = layerNumbers(tl);
    int videoLayers = 0;
    for (int n : layers) {
        videoLayers = std::max(videoLayers, n);
    }
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        const Track& track = tl.tracks[i];
        if (track.kind != TrackKind::Video || !track.visible) {
            continue;
        }
        const Clip* c = activeClip(track, frame);
        if (!c || c->kind != ClipKind::Camera) {
            continue;
        }
        if (a.camera) {
            a.ignoredCameras.push_back(c->id);
            continue;
        }
        a.camera = c->id;
        a.cameraTrack = i;
        a.cameraLayer = layers[i];
        a.firstLayer = layers[i] + 1;
        const int count = c->camera.targetLayers;
        a.lastLayer = count > 0 ? std::min(videoLayers, layers[i] + count) : videoLayers;
    }
    return a;
}

CameraTarget cameraTargetOf(const Timeline& tl, const CameraAssignment& a, std::size_t trackIndex, const Clip& clip)
{
    if (!isVisual(clip.kind)) {
        return CameraTarget::NotVisual;
    }
    if (!a.camera) {
        return CameraTarget::NoCamera;
    }
    if (clip.renderMode != RenderMode::Extended) {
        return CameraTarget::Standard;
    }
    if (clip.cameraExcluded) {
        return CameraTarget::Excluded;
    }
    const int layer = trackIndex < tl.tracks.size() ? layerNumbers(tl)[trackIndex] : 0;
    if (layer <= a.cameraLayer) {
        return CameraTarget::AboveCamera;
    }
    if (layer < a.firstLayer || layer > a.lastLayer) {
        return CameraTarget::OutsideRange;
    }
    return CameraTarget::Filmed;
}

std::vector<ClipId> filmedClips(const Timeline& tl, std::int64_t frame)
{
    std::vector<ClipId> out;
    const CameraAssignment a = cameraAt(tl, frame);
    if (!a.camera) {
        return out;
    }
    for (std::size_t i = 0; i < tl.tracks.size(); ++i) {
        const Track& track = tl.tracks[i];
        if (track.kind != TrackKind::Video || !track.visible) {
            continue;
        }
        if (const Clip* c = activeClip(track, frame); c && cameraTargetOf(tl, a, i, *c) == CameraTarget::Filmed) {
            out.push_back(c->id);
        }
    }
    return out;
}

} // namespace destiny::model
