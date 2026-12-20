#include "destiny/model/Project.h"

#include <algorithm>
#include <utility>

namespace destiny::model {

TrackKind trackKindFor(ClipKind kind) noexcept
{
    return kind == ClipKind::Audio ? TrackKind::Audio : TrackKind::Video;
}

bool isVisual(ClipKind kind) noexcept
{
    return kind == ClipKind::Video || kind == ClipKind::Image || kind == ClipKind::Text || kind == ClipKind::Custom ||
           kind == ClipKind::Null;
}

const char* toString(BlendMode mode) noexcept
{
    switch (mode) {
    case BlendMode::Normal: return "normal";
    case BlendMode::Add: return "add";
    case BlendMode::Subtract: return "subtract";
    case BlendMode::Multiply: return "multiply";
    case BlendMode::Screen: return "screen";
    case BlendMode::Overlay: return "overlay";
    case BlendMode::Lighten: return "lighten";
    case BlendMode::Darken: return "darken";
    case BlendMode::Luminosity: return "luminosity";
    case BlendMode::Color: return "color";
    case BlendMode::LinearBurn: return "linearBurn";
    case BlendMode::LinearLight: return "linearLight";
    case BlendMode::Difference: return "difference";
    }
    return "normal";
}

std::optional<BlendMode> blendModeFromString(std::string_view s) noexcept
{
    for (int i = 0; i < kBlendModeCount; ++i) {
        const auto m = static_cast<BlendMode>(i);
        if (s == toString(m)) {
            return m;
        }
    }
    return std::nullopt;
}

const char* toString(TextDecoration d) noexcept
{
    switch (d) {
    case TextDecoration::Custom: return "custom";
    case TextDecoration::Plain: return "plain";
    case TextDecoration::Shadow: return "shadow";
    case TextDecoration::ShadowLight: return "shadowLight";
    case TextDecoration::Outline: return "outline";
    case TextDecoration::OutlineThin: return "outlineThin";
    case TextDecoration::OutlineOnly: return "outlineOnly";
    case TextDecoration::OutlineOnlyThin: return "outlineOnlyThin";
    }
    return "custom";
}

std::optional<TextDecoration> textDecorationFromString(std::string_view s) noexcept
{
    for (int i = 0; i < kTextDecorationCount; ++i) {
        const auto d = static_cast<TextDecoration>(i);
        if (s == toString(d)) {
            return d;
        }
    }
    return std::nullopt;
}

TextStyle resolvedTextStyle(const TextStyle& style)
{
    TextStyle s = style;
    if (s.decoration == TextDecoration::Custom) {
        return s;
    }
    s.outline = false;
    s.shadow = false;
    s.fill = true;
    const double size = s.fontSize;
    switch (s.decoration) {
    case TextDecoration::Custom:
    case TextDecoration::Plain: break;
    case TextDecoration::Shadow:
    case TextDecoration::ShadowLight:
        s.shadow = true;
        s.shadowColor = (s.outlineColor & 0x00FFFFFFu) |
                        (s.decoration == TextDecoration::ShadowLight ? 0x80000000u : 0xFF000000u);
        s.shadowOffsetX = s.shadowOffsetY = size * kDecorationShadowOffset;
        s.shadowBlur = 0.0;
        break;
    case TextDecoration::Outline:
    case TextDecoration::OutlineThin:
    case TextDecoration::OutlineOnly:
    case TextDecoration::OutlineOnlyThin: {
        const bool thin = s.decoration == TextDecoration::OutlineThin || s.decoration == TextDecoration::OutlineOnlyThin;
        s.outline = true;
        s.outlineWidth = std::min(200.0, size * (thin ? kDecorationOutlineThin : kDecorationOutline));
        s.fill = s.decoration == TextDecoration::Outline || s.decoration == TextDecoration::OutlineThin;
        break;
    }
    }
    s.shadowOffsetX = std::min(1000.0, s.shadowOffsetX);
    s.shadowOffsetY = std::min(1000.0, s.shadowOffsetY);
    return s;
}

const char* toString(TrackMatte m) noexcept
{
    switch (m) {
    case TrackMatte::None: return "none";
    case TrackMatte::Alpha: return "alpha";
    case TrackMatte::AlphaInverted: return "alphaInverted";
    case TrackMatte::Luma: return "luma";
    case TrackMatte::LumaInverted: return "lumaInverted";
    }
    return "none";
}

std::optional<TrackMatte> trackMatteFromString(std::string_view s) noexcept
{
    for (auto m : {TrackMatte::None, TrackMatte::Alpha, TrackMatte::AlphaInverted, TrackMatte::Luma,
                   TrackMatte::LumaInverted}) {
        if (s == toString(m)) {
            return m;
        }
    }
    return std::nullopt;
}

bool hasSourceLength(ClipKind kind) noexcept
{
    return kind == ClipKind::Video || kind == ClipKind::Audio;
}

const Track* Timeline::findTrack(const TrackId& id) const
{
    for (const auto& t : tracks) {
        if (t.id == id) {
            return &t;
        }
    }
    return nullptr;
}

Track* Timeline::findTrack(const TrackId& id)
{
    return const_cast<Track*>(std::as_const(*this).findTrack(id));
}

std::optional<std::size_t> Timeline::trackIndex(const TrackId& id) const
{
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (tracks[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<ClipLocation> Timeline::locate(const ClipId& id) const
{
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        const auto& clips = tracks[t].clips;
        for (std::size_t c = 0; c < clips.size(); ++c) {
            if (clips[c].id == id) {
                return ClipLocation{t, c};
            }
        }
    }
    return std::nullopt;
}

const Clip* Timeline::findClip(const ClipId& id) const
{
    const auto loc = locate(id);
    return loc ? &tracks[loc->track].clips[loc->index] : nullptr;
}

std::int64_t Timeline::endFrame() const
{
    std::int64_t end = 0;
    for (const auto& t : tracks) {
        if (!t.clips.empty()) {
            end = std::max(end, t.clips.back().end());
        }
    }
    return end;
}

std::size_t Timeline::clipCount() const
{
    std::size_t n = 0;
    for (const auto& t : tracks) {
        n += t.clips.size();
    }
    return n;
}

std::string defaultTrackName(TrackKind kind, int number)
{
    return (kind == TrackKind::Video ? std::string("映像 ") : std::string("音声 ")) + std::to_string(number);
}

Track makeTrack(TrackKind kind, std::string name)
{
    Track t;
    t.id = Uuid::generate();
    t.kind = kind;
    t.name = std::move(name);
    return t;
}

Timeline defaultTimeline()
{
    Timeline tl;
    for (int i = 1; i <= 2; ++i) {
        tl.tracks.push_back(makeTrack(TrackKind::Video, defaultTrackName(TrackKind::Video, i)));
    }
    for (int i = 1; i <= 2; ++i) {
        tl.tracks.push_back(makeTrack(TrackKind::Audio, defaultTrackName(TrackKind::Audio, i)));
    }
    return tl;
}

Project::Project()
{
    reset();
}

Scene* Project::findScene(const SceneId& id)
{
    for (auto& s : m_scenes) {
        if (s.id == id) {
            return &s;
        }
    }
    return nullptr;
}

void Project::reset()
{
    settings = RenderSettings{};
    m_assets.restore({});
    m_scenes.clear();
    m_scenes.push_back(Scene{Uuid::generate(), "メイン", defaultTimeline()});
}

void Project::assign(ProjectData data)
{
    settings = data.settings;
    m_assets.restore(std::move(data.assets));
    m_scenes = std::move(data.scenes);
    if (m_scenes.empty()) {
        m_scenes.push_back(Scene{Uuid::generate(), "メイン", defaultTimeline()});
    }
}

bool isAssetUsed(const Project& project, const AssetId& id)
{
    for (const auto& scene : project.scenes()) {
        for (const auto& track : scene.timeline.tracks) {
            for (const auto& clip : track.clips) {
                if (clip.asset && *clip.asset == id) {
                    return true;
                }
            }
        }
    }
    return false;
}

const char* toString(TrackKind kind) noexcept
{
    return kind == TrackKind::Video ? "video" : "audio";
}

const char* toString(ClipKind kind) noexcept
{
    switch (kind) {
    case ClipKind::Video: return "video";
    case ClipKind::Audio: return "audio";
    case ClipKind::Image: return "image";
    case ClipKind::Text: return "text";
    case ClipKind::Camera: return "camera";
    case ClipKind::Custom: return "custom";
    case ClipKind::Null: return "null";
    }
    return "video";
}

std::optional<TrackKind> trackKindFromString(std::string_view s) noexcept
{
    if (s == "video") {
        return TrackKind::Video;
    }
    if (s == "audio") {
        return TrackKind::Audio;
    }
    return std::nullopt;
}

std::optional<ClipKind> clipKindFromString(std::string_view s) noexcept
{
    for (auto k : {ClipKind::Video, ClipKind::Audio, ClipKind::Image, ClipKind::Text, ClipKind::Camera, ClipKind::Custom, ClipKind::Null}) {
        if (s == toString(k)) {
            return k;
        }
    }
    return std::nullopt;
}

} // namespace destiny::model
