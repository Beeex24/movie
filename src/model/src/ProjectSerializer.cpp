#include "destiny/model/ProjectSerializer.h"

#include "destiny/model/TimelineEdit.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string_view>
#include <system_error>
#include <unordered_set>

namespace destiny::model {

namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr const char* kFormatId = "destiny-project";
constexpr const char* kLegacyFormatId = "kumiki-project";

// ---- primitives -------------------------------------------------------------

std::string utf8(const fs::path& p)
{
    const std::u8string s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

fs::path fromUtf8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

/// Thrown (and caught in parseProject) for semantic errors in the file.
struct FormatError {
    std::string message;
};

[[noreturn]] void fail(const std::string& message)
{
    throw FormatError{message};
}

Uuid parseId(const json& j, const char* what)
{
    if (!j.is_string()) {
        fail(std::string(what) + " のIDがありません");
    }
    const auto id = Uuid::parse(j.get<std::string>());
    if (!id || id->isNull()) {
        fail(std::string(what) + " のIDが不正です");
    }
    return *id;
}

json idOrNull(const std::optional<Uuid>& id)
{
    return id ? json(id->toString()) : json(nullptr);
}

json rationalToJson(const Rational& r)
{
    return {{"num", r.num()}, {"den", r.den()}};
}

Rational rationalFromJson(const json& j)
{
    const auto r = Rational::create(j.at("num").get<std::int64_t>(), j.at("den").get<std::int64_t>());
    if (!r) {
        fail("分数の値が不正です");
    }
    return *r;
}

// ---- media info -------------------------------------------------------------

json videoToJson(const VideoStreamInfo& v)
{
    json j = {{"codec", v.codec},
              {"width", v.width},
              {"height", v.height},
              {"sampleAspectRatio", rationalToJson(v.sampleAspectRatio)},
              {"variableFrameRate", v.variableFrameRate},
              {"pixelFormat", v.pixelFormat},
              {"rotation", v.rotationDegrees},
              {"bitRate", v.bitRate},
              {"frameCount", v.frameCount}};
    j["frameRate"] = v.frameRate ? rationalToJson(v.frameRate->rational()) : json(nullptr);
    return j;
}

VideoStreamInfo videoFromJson(const json& j)
{
    VideoStreamInfo v;
    v.codec = j.value("codec", "");
    v.width = j.value("width", 0);
    v.height = j.value("height", 0);
    if (j.contains("sampleAspectRatio")) {
        v.sampleAspectRatio = rationalFromJson(j.at("sampleAspectRatio"));
    }
    if (j.contains("frameRate") && !j.at("frameRate").is_null()) {
        v.frameRate = FrameRate::fromRational(rationalFromJson(j.at("frameRate")));
    }
    v.variableFrameRate = j.value("variableFrameRate", false);
    v.pixelFormat = j.value("pixelFormat", "");
    v.rotationDegrees = j.value("rotation", 0);
    v.bitRate = j.value("bitRate", std::int64_t{0});
    v.frameCount = j.value("frameCount", std::int64_t{0});
    return v;
}

json audioToJson(const AudioStreamInfo& a)
{
    return {{"codec", a.codec},         {"sampleRate", a.sampleRate},     {"channels", a.channels},
            {"channelLayout", a.channelLayout}, {"sampleFormat", a.sampleFormat}, {"bitRate", a.bitRate}};
}

AudioStreamInfo audioFromJson(const json& j)
{
    AudioStreamInfo a;
    a.codec = j.value("codec", "");
    a.sampleRate = j.value("sampleRate", 0);
    a.channels = j.value("channels", 0);
    a.channelLayout = j.value("channelLayout", "");
    a.sampleFormat = j.value("sampleFormat", "");
    a.bitRate = j.value("bitRate", std::int64_t{0});
    return a;
}

const char* toString(MediaKind k)
{
    switch (k) {
    case MediaKind::Video: return "video";
    case MediaKind::Audio: return "audio";
    case MediaKind::Image: return "image";
    }
    return "video";
}

json infoToJson(const MediaInfo& i)
{
    json j = {{"kind", toString(i.kind)},
              {"container", i.containerName},
              {"containerLongName", i.containerLongName},
              {"fileSize", i.fileSize},
              {"bitRate", i.bitRate},
              {"videoStreams", i.videoStreamCount},
              {"audioStreams", i.audioStreamCount},
              {"attachedPicture", i.hasAttachedPicture}};
    j["duration"] = i.duration ? json(i.duration->ticks()) : json(nullptr);
    j["video"] = i.video ? videoToJson(*i.video) : json(nullptr);
    j["audio"] = i.audio ? audioToJson(*i.audio) : json(nullptr);
    return j;
}

MediaInfo infoFromJson(const json& j)
{
    MediaInfo i;
    const std::string kind = j.value("kind", "video");
    i.kind = kind == "audio" ? MediaKind::Audio : (kind == "image" ? MediaKind::Image : MediaKind::Video);
    i.containerName = j.value("container", "");
    i.containerLongName = j.value("containerLongName", "");
    i.fileSize = j.value("fileSize", std::uint64_t{0});
    i.bitRate = j.value("bitRate", std::int64_t{0});
    i.videoStreamCount = j.value("videoStreams", 0);
    i.audioStreamCount = j.value("audioStreams", 0);
    i.hasAttachedPicture = j.value("attachedPicture", false);
    if (j.contains("duration") && !j.at("duration").is_null()) {
        i.duration = Time::fromTicks(j.at("duration").get<std::int64_t>());
    }
    if (j.contains("video") && !j.at("video").is_null()) {
        i.video = videoFromJson(j.at("video"));
    }
    if (j.contains("audio") && !j.at("audio").is_null()) {
        i.audio = audioFromJson(j.at("audio"));
    }
    return i;
}

// ---- object properties -------------------------------------------------------------

std::string colorToString(std::uint32_t argb)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%08X", argb);
    return buf;
}

std::uint32_t colorFromJson(const json& j, const char* key, std::uint32_t fallback)
{
    if (!j.contains(key) || !j.at(key).is_string()) {
        return fallback;
    }
    const std::string s = j.at(key).get<std::string>();
    if (s.size() != 9 || s[0] != '#') {
        fail(std::string("色の形式が不正です: ") + s);
    }
    std::uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(s.data() + 1, s.data() + s.size(), value, 16);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        fail(std::string("色の形式が不正です: ") + s);
    }
    return value;
}

const char* alignToString(TextAlign a)
{
    return a == TextAlign::Left ? "left" : (a == TextAlign::Right ? "right" : "center");
}

json transformToJson(const Transform& t)
{
    return {{"x", t.x},
            {"y", t.y},
            {"scaleX", t.scaleX},
            {"scaleY", t.scaleY},
            {"rotation", t.rotation},
            {"opacity", t.opacity},
            {"z", t.z},
            {"rotationX", t.rotationX},
            {"rotationY", t.rotationY},
            {"scaleZ", t.scaleZ},
            {"anchorX", t.anchorX},
            {"anchorY", t.anchorY},
            {"anchorZ", t.anchorZ}};
}

Transform transformFromJson(const json& j)
{
    Transform t;
    t.x = j.value("x", 0.0);
    t.y = j.value("y", 0.0);
    t.scaleX = j.value("scaleX", 1.0);
    t.scaleY = j.value("scaleY", 1.0);
    t.rotation = j.value("rotation", 0.0);
    t.opacity = j.value("opacity", 1.0);
    t.z = j.value("z", 0.0);
    t.rotationX = j.value("rotationX", 0.0);
    t.rotationY = j.value("rotationY", 0.0);
    t.scaleZ = j.value("scaleZ", 1.0);
    t.anchorX = j.value("anchorX", 0.0);
    t.anchorY = j.value("anchorY", 0.0);
    t.anchorZ = j.value("anchorZ", 0.0);
    return t;
}

json cameraToJson(const CameraSettings& c)
{
    return {{"x", c.x},
            {"y", c.y},
            {"z", c.z},
            {"rotationX", c.rotationX},
            {"rotationY", c.rotationY},
            {"rotationZ", c.rotationZ},
            {"focalLength", c.focalLength},
            {"zoom", c.zoom},
            {"useTarget", c.useTarget},
            {"targetX", c.targetX},
            {"targetY", c.targetY},
            {"targetZ", c.targetZ},
            {"targetLayers", c.targetLayers}};
}

CameraSettings cameraFromJson(const json& j)
{
    CameraSettings c;
    c.x = j.value("x", c.x);
    c.y = j.value("y", c.y);
    c.z = j.value("z", c.z);
    c.rotationX = j.value("rotationX", c.rotationX);
    c.rotationY = j.value("rotationY", c.rotationY);
    c.rotationZ = j.value("rotationZ", c.rotationZ);
    c.focalLength = j.value("focalLength", c.focalLength);
    c.zoom = j.value("zoom", c.zoom);
    c.useTarget = j.value("useTarget", c.useTarget);
    c.targetX = j.value("targetX", c.targetX);
    c.targetY = j.value("targetY", c.targetY);
    c.targetZ = j.value("targetZ", c.targetZ);
    c.targetLayers = j.value("targetLayers", c.targetLayers);
    return c;
}

json textStyleToJson(const TextStyle& s)
{
    return {{"font", s.fontFamily},
            {"size", s.fontSize},
            {"bold", s.bold},
            {"italic", s.italic},
            {"color", colorToString(s.color)},
            {"align", alignToString(s.align)},
            {"lineSpacing", s.lineSpacing},
            {"letterSpacing", s.letterSpacing},
            {"outline", s.outline},
            {"outlineColor", colorToString(s.outlineColor)},
            {"outlineWidth", s.outlineWidth},
            {"shadow", s.shadow},
            {"shadowColor", colorToString(s.shadowColor)},
            {"shadowOffsetX", s.shadowOffsetX},
            {"shadowOffsetY", s.shadowOffsetY},
            {"shadowBlur", s.shadowBlur},
            {"background", s.background},
            {"backgroundColor", colorToString(s.backgroundColor)},
            {"backgroundPadding", s.backgroundPadding},
            {"autoScroll", s.autoScroll},
            {"decoration", toString(s.decoration)},
            {"fill", s.fill}};
}

TextStyle textStyleFromJson(const json& j)
{
    const TextStyle d;
    TextStyle s;
    s.fontFamily = j.value("font", d.fontFamily);
    s.fontSize = j.value("size", d.fontSize);
    s.bold = j.value("bold", d.bold);
    s.italic = j.value("italic", d.italic);
    s.color = colorFromJson(j, "color", d.color);
    const std::string align = j.value("align", "center");
    s.align = align == "left" ? TextAlign::Left : (align == "right" ? TextAlign::Right : TextAlign::Center);
    s.lineSpacing = j.value("lineSpacing", d.lineSpacing);
    s.letterSpacing = j.value("letterSpacing", d.letterSpacing);
    s.outline = j.value("outline", d.outline);
    s.outlineColor = colorFromJson(j, "outlineColor", d.outlineColor);
    s.outlineWidth = j.value("outlineWidth", d.outlineWidth);
    s.shadow = j.value("shadow", d.shadow);
    s.shadowColor = colorFromJson(j, "shadowColor", d.shadowColor);
    s.shadowOffsetX = j.value("shadowOffsetX", d.shadowOffsetX);
    s.shadowOffsetY = j.value("shadowOffsetY", d.shadowOffsetY);
    s.shadowBlur = j.value("shadowBlur", d.shadowBlur);
    s.background = j.value("background", d.background);
    s.backgroundColor = colorFromJson(j, "backgroundColor", d.backgroundColor);
    s.backgroundPadding = j.value("backgroundPadding", d.backgroundPadding);
    s.autoScroll = j.value("autoScroll", d.autoScroll);
    const auto decoration = textDecorationFromString(j.value("decoration", std::string("custom")));
    if (!decoration) {
        fail("不明な文字の装飾です");
    }
    s.decoration = *decoration;
    s.fill = j.value("fill", d.fill);
    return s;
}

// ---- timeline -------------------------------------------------------------------

json animationsToJson(const std::map<std::string, Animation>& animations)
{
    json out = json::object();
    for (const auto& [path, anim] : animations) {
        if (anim.empty()) {
            continue;
        }
        json keys = json::array();
        for (const auto& k : anim.keys) {
            json kj = {{"frame", k.frame}, {"value", k.value}, {"interp", toString(k.interp)}};
            if (k.interp == Interpolation::Bezier) {
                kj["bezier"] = {k.bezier[0], k.bezier[1], k.bezier[2], k.bezier[3]};
            }
            keys.push_back(std::move(kj));
        }
        if (anim.motion == Motion{}) {
            out[path] = keys; // the plain form of format 11 and older
            continue;
        }
        const Motion& m = anim.motion;
        out[path] = {{"keys", keys},
                     {"motion",
                      {{"mode", toString(m.mode)},
                       {"accelerate", m.accelerate},
                       {"decelerate", m.decelerate},
                       {"amount", m.amount},
                       {"interval", m.interval},
                       {"seed", m.seed},
                       {"smooth", m.smooth}}}};
    }
    return out;
}

std::map<std::string, Animation> animationsFromJson(const json& j)
{
    std::map<std::string, Animation> out;
    for (const auto& [path, value] : j.items()) {
        Animation a;
        // Format 12: {"keys": [...], "motion": {...}}; older: the keys alone.
        const json& keys = value.is_object() ? value.at("keys") : value;
        if (!keys.is_array()) {
            fail("キーフレームの形式が不正です");
        }
        if (value.is_object() && value.contains("motion")) {
            const json& mj = value.at("motion");
            const auto mode = motionModeFromString(mj.value("mode", "perKey"));
            if (!mode) {
                fail("不明な移動方法です");
            }
            a.motion.mode = *mode;
            a.motion.accelerate = mj.value("accelerate", false);
            a.motion.decelerate = mj.value("decelerate", false);
            a.motion.amount = mj.value("amount", 1.0);
            a.motion.interval = mj.value("interval", std::int64_t{10});
            a.motion.seed = mj.value("seed", std::uint32_t{0});
            a.motion.smooth = mj.value("smooth", false);
            if (!validMotion(a.motion)) {
                fail("移動方法の設定が範囲外です");
            }
        }
        for (const auto& kj : keys) {
            Keyframe k;
            k.frame = kj.at("frame").get<std::int64_t>();
            k.value = kj.at("value").get<double>();
            const auto interp = interpolationFromString(kj.value("interp", "linear"));
            if (!interp) {
                fail("不明な補間方式です");
            }
            k.interp = *interp;
            if (kj.contains("bezier")) {
                const auto& b = kj.at("bezier");
                if (!b.is_array() || b.size() != 4) {
                    fail("ベジェ曲線の制御点が不正です");
                }
                for (std::size_t i = 0; i < 4; ++i) {
                    k.bezier[i] = b.at(i).get<double>();
                }
                if (!validBezier(k.bezier)) {
                    fail("ベジェ曲線の制御点が範囲外です");
                }
            }
            if (!std::isfinite(k.value)) {
                fail("キーフレームの値が不正です");
            }
            if (a.find(k.frame)) {
                fail("同じフレームにキーフレームが重複しています");
            }
            a.set(k);
        }
        if (!a.empty()) {
            out[path] = std::move(a);
        }
    }
    return out;
}

json effectsToJson(const std::vector<Effect>& effects)
{
    json out = json::array();
    for (const auto& e : effects) {
        const EffectInfo* info = findEffectInfo(e.type);
        json params = json::object();
        for (const auto& [key, value] : e.params) {
            const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr;
            if (p && p->type == EffectParamType::Bool) {
                params[key] = value >= 0.5;
            } else if (p && p->type == EffectParamType::Color) {
                params[key] = colorToString(static_cast<std::uint32_t>(value)); // "#RRGGBBAA"
            } else {
                params[key] = value;
            }
        }
        for (const auto& [key, value] : e.text) {
            params[key] = value; // text parameters (and strings of unknown effects) as strings
        }
        json ej = {{"id", e.id.toString()},
                   {"type", e.type},
                   {"version", e.version},
                   {"enabled", e.enabled},
                   {"params", params},
                   {"animations", animationsToJson(e.animations)}};
        if (!e.name.empty()) {
            ej["name"] = e.name;
        }
        out.push_back(std::move(ej));
    }
    return out;
}

std::vector<Effect> effectsFromJson(const json& j)
{
    std::vector<Effect> out;
    for (const auto& ej : j) {
        Effect e;
        e.id = parseId(ej.at("id"), "エフェクト");
        e.type = ej.at("type").get<std::string>();
        if (e.type.empty()) {
            fail("エフェクトの種類が空です");
        }
        e.version = ej.value("version", 1);
        e.enabled = ej.value("enabled", true);
        e.name = ej.value("name", "");
        const EffectInfo* info = findEffectInfo(e.type);
        if (ej.contains("params")) {
            for (const auto& [key, value] : ej.at("params").items()) {
                const EffectParamInfo* p = info ? info->paramForNumericKey(key) : nullptr;
                if (value.is_boolean()) {
                    e.params[key] = value.get<bool>() ? 1.0 : 0.0;
                } else if (value.is_number()) {
                    e.params[key] = value.get<double>();
                } else if (value.is_string()) {
                    const std::string s = value.get<std::string>();
                    if (p && p->type == EffectParamType::Color) {
                        const auto rgba = colorFromString(s);
                        if (!rgba) {
                            fail("色の値が不正です：" + s);
                        }
                        e.params[key] = static_cast<double>(*rgba);
                    } else {
                        e.text[key] = s; // text parameter (or a string of an unknown effect: kept)
                    }
                } // other value kinds (from future versions) are ignored
            }
        }
        if (ej.contains("animations")) {
            e.animations = animationsFromJson(ej.at("animations"));
        }
        normalizeEffect(e);
        out.push_back(std::move(e));
    }
    return out;
}

json clipToJson(const Clip& c)
{
    json j = {{"id", c.id.toString()},
            {"kind", toString(c.kind)},
            {"name", c.name},
            {"asset", idOrNull(c.asset)},
            {"start", c.start},
            {"duration", c.duration},
            {"sourceIn", c.sourceIn.ticks()},
            {"link", idOrNull(c.link)},
            {"enabled", c.enabled},
            {"text", c.text},
            {"transform", transformToJson(c.transform)},
            {"renderMode", c.renderMode == RenderMode::Extended ? "extended" : "standard"},
            {"cameraExcluded", c.cameraExcluded},
            {"fade", {{"in", c.fade.inFrames}, {"out", c.fade.outFrames}}},
            {"volume", c.volume},
            {"textStyle", textStyleToJson(c.textStyle)},
            {"effects", effectsToJson(c.effects)},
            {"animations", animationsToJson(c.animations)}};
    if (c.kind == ClipKind::Camera) {
        j["camera"] = cameraToJson(c.camera);
    }
    if (c.blendMode != BlendMode::Normal) {
        j["blendMode"] = toString(c.blendMode);
    }
    if (c.trackMatte != TrackMatte::None) {
        j["trackMatte"] = toString(c.trackMatte);
        j["matteKeepSource"] = c.matteKeepSource;
    }
    if (c.generator) {
        j["generator"] = effectsToJson({*c.generator}).at(0);
    }
    if (c.transitionIn) {
        j["transitionIn"] = {{"duration", c.transitionIn->duration},
                             {"effect", effectsToJson({c.transitionIn->effect}).at(0)}};
    }
    if (c.parent) {
        j["parent"] = c.parent->toString();
    }
    if (c.pathFollow != PathFollow{}) {
        j["pathFollow"] = {{"path", idOrNull(c.pathFollow.path)},
                           {"progress", c.pathFollow.progress},
                           {"orient", c.pathFollow.orient}};
    }
    if (!c.expressions.empty()) {
        json ex = json::object();
        for (const auto& [path, code] : c.expressions) {
            ex[path] = code;
        }
        j["expressions"] = std::move(ex);
    }
    if (!c.motionTracks.empty()) {
        json tracks = json::array();
        for (const MotionTrack& t : c.motionTracks) {
            json points = json::array();
            for (const auto& [f, p] : t.points) {
                points.push_back(json::array({f, p.x, p.y, p.confidence}));
            }
            tracks.push_back({{"id", t.id.toString()},
                              {"name", t.name},
                              {"patternSize", t.patternSize},
                              {"searchSize", t.searchSize},
                              {"points", std::move(points)}});
        }
        j["motionTracks"] = std::move(tracks);
    }
    return j;
}

Clip clipFromJson(const json& j)
{
    Clip c;
    c.id = parseId(j.at("id"), "クリップ");
    const auto kind = clipKindFromString(j.at("kind").get<std::string>());
    if (!kind) {
        fail("不明なクリップの種類です");
    }
    c.kind = *kind;
    c.name = j.value("name", "");
    if (j.contains("asset") && !j.at("asset").is_null()) {
        c.asset = parseId(j.at("asset"), "素材参照");
    }
    c.start = j.at("start").get<std::int64_t>();
    c.duration = j.at("duration").get<std::int64_t>();
    c.sourceIn = Time::fromTicks(j.value("sourceIn", std::int64_t{0}));
    if (j.contains("link") && !j.at("link").is_null()) {
        c.link = parseId(j.at("link"), "リンク");
    }
    c.enabled = j.value("enabled", true);
    c.text = j.value("text", "");
    if (j.contains("transform")) {
        c.transform = transformFromJson(j.at("transform"));
    }
    if (c.kind == ClipKind::Camera && j.contains("camera")) {
        c.camera = cameraFromJson(j.at("camera"));
    }
    c.cameraExcluded = j.value("cameraExcluded", false);
    if (j.contains("renderMode")) {
        const std::string mode = j.at("renderMode").get<std::string>();
        if (mode == "extended") {
            c.renderMode = RenderMode::Extended;
        } else if (mode != "standard") {
            fail("不明な描画方式です: " + mode);
        }
    }
    if (j.contains("trackMatte")) {
        const auto matte = trackMatteFromString(j.at("trackMatte").get<std::string>());
        if (!matte) {
            fail("不明なトラックマットです: " + j.at("trackMatte").get<std::string>());
        }
        c.trackMatte = *matte;
        c.matteKeepSource = j.value("matteKeepSource", false);
    }
    if (j.contains("blendMode")) {
        const auto blend = blendModeFromString(j.at("blendMode").get<std::string>());
        if (!blend) {
            fail("不明な合成モードです: " + j.at("blendMode").get<std::string>());
        }
        c.blendMode = *blend;
    }
    if (j.contains("fade")) {
        c.fade.inFrames = j.at("fade").value("in", std::int64_t{0});
        c.fade.outFrames = j.at("fade").value("out", std::int64_t{0});
    }
    c.volume = j.value("volume", 1.0);
    if (j.contains("textStyle")) {
        c.textStyle = textStyleFromJson(j.at("textStyle"));
    }
    if (j.contains("generator")) {
        c.generator = effectsFromJson(json::array({j.at("generator")})).at(0);
    }
    if (j.contains("effects")) {
        c.effects = effectsFromJson(j.at("effects"));
    }
    if (j.contains("animations")) {
        c.animations = animationsFromJson(j.at("animations"));
    }
    if (j.contains("transitionIn") && !j.at("transitionIn").is_null()) {
        const json& tj = j.at("transitionIn");
        Transition t;
        t.duration = tj.at("duration").get<std::int64_t>();
        t.effect = effectsFromJson(json::array({tj.at("effect")})).at(0);
        c.transitionIn = std::move(t);
    }
    if (j.contains("parent") && !j.at("parent").is_null()) {
        c.parent = parseId(j.at("parent"), "親オブジェクト");
    }
    if (j.contains("pathFollow")) {
        const json& pj = j.at("pathFollow");
        if (pj.contains("path") && !pj.at("path").is_null()) {
            c.pathFollow.path = parseId(pj.at("path"), "パス");
        }
        c.pathFollow.progress = std::clamp(pj.value("progress", 0.0), 0.0, 100.0);
        c.pathFollow.orient = pj.value("orient", false);
    }
    if (j.contains("motionTracks")) {
        for (const json& tj : j.at("motionTracks")) {
            MotionTrack t;
            t.id = parseId(tj.at("id"), "トラック");
            t.name = tj.value("name", "");
            t.patternSize = tj.value("patternSize", 40);
            t.searchSize = tj.value("searchSize", 120);
            for (const json& pj : tj.at("points")) {
                if (!pj.is_array() || pj.size() < 3) {
                    fail("追跡の点が不正です");
                }
                TrackPoint p;
                p.x = pj.at(1).get<double>();
                p.y = pj.at(2).get<double>();
                p.confidence = pj.size() > 3 ? pj.at(3).get<double>() : 1.0;
                t.points[pj.at(0).get<std::int64_t>()] = p;
            }
            c.motionTracks.push_back(std::move(t));
        }
    }
    if (j.contains("expressions")) {
        for (const auto& [path, code] : j.at("expressions").items()) {
            if (code.is_string() && !code.get<std::string>().empty()) {
                c.expressions[path] = code.get<std::string>();
            }
        }
    }
    return c;
}

json trackToJson(const Track& t)
{
    json clips = json::array();
    for (const auto& c : t.clips) {
        clips.push_back(clipToJson(c));
    }
    return {{"id", t.id.toString()}, {"kind", toString(t.kind)}, {"name", t.name},     {"locked", t.locked},
            {"visible", t.visible},  {"muted", t.muted},         {"volume", t.volume}, {"clips", clips}};
}

Track trackFromJson(const json& j)
{
    Track t;
    t.id = parseId(j.at("id"), "トラック");
    const auto kind = trackKindFromString(j.at("kind").get<std::string>());
    if (!kind) {
        fail("不明なトラックの種類です");
    }
    t.kind = *kind;
    t.name = j.value("name", "");
    t.locked = j.value("locked", false);
    t.visible = j.value("visible", true);
    t.muted = j.value("muted", false);
    t.volume = j.value("volume", 1.0);
    if (!(t.volume >= 0.0 && t.volume <= 4.0)) {
        fail("トラック音量が範囲外です");
    }
    for (const auto& cj : j.at("clips")) {
        t.clips.push_back(clipFromJson(cj));
    }
    std::stable_sort(t.clips.begin(), t.clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; });
    return t;
}

// ---- migration --------------------------------------------------------------------

/// v1 -> v2 (Phase 5): clips gained transform / fade / volume / textStyle.
/// Missing values default to "no change", except text size: v1 drew all
/// text at 7% of the project height, which is kept so old projects look the same.
void migrate_1_to_2(json& doc)
{
    const int height = doc.at("settings").value("height", 1080);
    for (auto& scene : doc.at("scenes")) {
        for (auto& track : scene.at("tracks")) {
            for (auto& clip : track.at("clips")) {
                if (clip.value("kind", "") == "text") {
                    clip["textStyle"] = textStyleToJson(TextStyle{});
                    clip["textStyle"]["size"] = static_cast<double>(std::max(8, height * 7 / 100));
                }
            }
        }
    }
}

/// v2 -> v3 (Phase 6): tracks gained "volume" (default 1.0 = unchanged).
void migrate_2_to_3(json& doc)
{
    for (auto& scene : doc.at("scenes")) {
        for (auto& track : scene.at("tracks")) {
            if (!track.contains("volume")) {
                track["volume"] = 1.0;
            }
        }
    }
}

/// v3 -> v4 (Phase 7): clips gained "effects" (missing = no effects). Nothing
/// to convert; the version number makes older apps refuse files whose
/// effects they would silently drop.
void migrate_3_to_4(json& /*doc*/) {}

/// v4 -> v5 (Phase 8): clips and effects gained "animations" (keyframes;
/// missing = none). Nothing to convert.
void migrate_4_to_5(json& /*doc*/) {}

/// v5 -> v6 (effect system): effects gained "name", and "params" may hold
/// strings (text parameters, colors as "#RRGGBBAA"). Nothing to convert.
void migrate_5_to_6(json& /*doc*/) {}
/// v6 -> v7 (effect phase 6): clips gained "transitionIn" (シーンチェンジ;
/// missing = none). Nothing to convert; the version marks files that older
/// versions would open without their transitions.
void migrate_6_to_7(json& /*doc*/) {}
/// v7 -> v8 (camera phase 1): clips gained "renderMode" (missing = standard)
/// and the 3D placement values (missing = 0, scaleZ 1). Nothing to convert;
/// the version keeps older versions from dropping the 3D placement.
void migrate_7_to_8(json& /*doc*/) {}
/// v8 -> v9 (camera phase 3): clips of kind "camera" with "camera"
/// settings. Nothing to convert (older files have no cameras).
void migrate_8_to_9(json& /*doc*/) {}
/// v9 -> v10 (camera phase 4): clips gained "cameraExcluded" (missing =
/// false) and "targetLayers" of cameras limits what they film. Nothing to
/// convert; older versions would film excluded objects.
void migrate_9_to_10(json& /*doc*/) {}
/// v10 -> v11 (camera phase 6): camera values can be keyframed
/// ("camera.x" ...), keyframes gained the curves "smooth" and "bezier"
/// (with "bezier": [x1, y1, x2, y2]). Nothing to convert.
void migrate_10_to_11(json& /*doc*/) {}
/// v11 -> v12 (移動方法): an animation may be {"keys": [...], "motion": {...}}
/// instead of the keys alone. Nothing to convert; older versions would
/// ignore the motion.
void migrate_11_to_12(json& /*doc*/) {}
/// v12 -> v13: clips gained "blendMode" (合成モード; missing = normal) and
/// text styles "autoScroll" (missing = off). Nothing to convert.
void migrate_12_to_13(json& /*doc*/) {}
/// v13 -> v14: text styles gained "decoration" (文字の装飾; missing =
/// custom, the values as they are) and "fill" (missing = true).
void migrate_13_to_14(json& /*doc*/) {}
/// v14 -> v15: clips of kind "custom" (カスタムオブジェクト) with a
/// "generator" (an effect-like object). Nothing to convert.
void migrate_14_to_15(json& /*doc*/) {}
/// v15 -> v16: clips gained "trackMatte" / "matteKeepSource" (missing = none).
/// Effects gained types (chroma key, mask, tone curve ...). Nothing to convert.
void migrate_15_to_16(json& /*doc*/) {}
/// v16 -> v17: clips of kind "null"; clips gained "parent", "pathFollow" and
/// "expressions" (missing = none). Nothing to convert.
void migrate_16_to_17(json& /*doc*/) {}
/// v17 -> v18: video clips gained "motionTracks" (モーショントラッキング;
/// missing = none). Nothing to convert.
void migrate_17_to_18(json& /*doc*/) {}

/// Upgrades older documents in place to kProjectFormatVersion. Each step
/// converts version N to N+1.
void migrate(json& doc)
{
    int version = doc.at("formatVersion").get<int>();
    while (version < kProjectFormatVersion) {
        switch (version) {
        case 1: migrate_1_to_2(doc); break;
        case 2: migrate_2_to_3(doc); break;
        case 3: migrate_3_to_4(doc); break;
        case 4: migrate_4_to_5(doc); break;
        case 5: migrate_5_to_6(doc); break;
        case 6: migrate_6_to_7(doc); break;
        case 7: migrate_7_to_8(doc); break;
        case 8: migrate_8_to_9(doc); break;
        case 9: migrate_9_to_10(doc); break;
        case 10: migrate_10_to_11(doc); break;
        case 11: migrate_11_to_12(doc); break;
        case 12: migrate_12_to_13(doc); break;
        case 13: migrate_13_to_14(doc); break;
        case 14: migrate_14_to_15(doc); break;
        case 15: migrate_15_to_16(doc); break;
        case 16: migrate_16_to_17(doc); break;
        case 17: migrate_17_to_18(doc); break;
        default: fail("このバージョンのプロジェクトファイルは読み込めません（formatVersion " + std::to_string(version) + "）");
        }
        ++version;
        doc["formatVersion"] = version;
    }
}

} // namespace

std::string serializeProject(const Project& project, const fs::path& projectFile)
{
    const fs::path baseDir = projectFile.empty() ? fs::path() : projectFile.parent_path();

    json assets = json::array();
    for (const auto& a : project.assets().assets()) {
        json aj = {{"id", a.id.toString()}, {"path", utf8(a.path)}};
        if (!baseDir.empty()) {
            const fs::path rel = a.path.lexically_relative(baseDir);
            aj["relativePath"] = rel.empty() ? json(nullptr) : json(utf8(rel));
        }
        aj["info"] = a.info ? infoToJson(*a.info) : json(nullptr);
        assets.push_back(std::move(aj));
    }

    json scenes = json::array();
    for (const auto& s : project.scenes()) {
        json tracks = json::array();
        for (const auto& t : s.timeline.tracks) {
            tracks.push_back(trackToJson(t));
        }
        scenes.push_back({{"id", s.id.toString()}, {"name", s.name}, {"tracks", tracks}});
    }

    const auto& st = project.settings;
    json doc = {{"format", kFormatId},
                {"formatVersion", kProjectFormatVersion},
                {"settings",
                 {{"width", st.width},
                  {"height", st.height},
                  {"frameRate", rationalToJson(st.frameRate.rational())},
                  {"sampleRate", st.sampleRate}}},
                {"assets", assets},
                {"scenes", scenes}};
    return doc.dump(2);
}

bool isProjectFileName(const std::string& fileName)
{
    auto endsWithNoCase = [&](std::string_view suffix) {
        if (fileName.size() < suffix.size()) {
            return false;
        }
        for (std::size_t i = 0; i < suffix.size(); ++i) {
            const char a = fileName[fileName.size() - suffix.size() + i];
            const char lower = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
            if (lower != suffix[i]) {
                return false;
            }
        }
        return true;
    };
    return endsWithNoCase(kProjectFileExtension) || endsWithNoCase(kLegacyProjectFileExtension);
}

LoadResult parseProject(const std::string& text, const fs::path& projectFile)
{
    LoadResult result;
    try {
        json doc = json::parse(text);
        const std::string formatId = doc.is_object() ? doc.value("format", "") : std::string();
        if (formatId != kFormatId && formatId != kLegacyFormatId) {
            fail("Destiny のプロジェクトファイルではありません");
        }
        if (!doc.contains("formatVersion") || !doc.at("formatVersion").is_number_integer()) {
            fail("formatVersion がありません");
        }
        const int version = doc.at("formatVersion").get<int>();
        if (version > kProjectFormatVersion) {
            fail("より新しいバージョンの Destiny で作成されたファイルです（formatVersion " + std::to_string(version) +
                 "）。アプリを更新してください");
        }
        migrate(doc);

        ProjectData data;
        const json& st = doc.at("settings");
        data.settings.width = st.at("width").get<int>();
        data.settings.height = st.at("height").get<int>();
        const auto fr = FrameRate::fromRational(rationalFromJson(st.at("frameRate")));
        if (!fr || data.settings.width <= 0 || data.settings.height <= 0) {
            fail("プロジェクト設定が不正です");
        }
        data.settings.frameRate = *fr;
        data.settings.sampleRate = st.value("sampleRate", 48000);

        const fs::path baseDir = projectFile.empty() ? fs::path() : projectFile.parent_path();
        std::unordered_set<Uuid> assetIds;
        for (const auto& aj : doc.at("assets")) {
            MediaAsset a;
            a.id = parseId(aj.at("id"), "素材");
            if (!assetIds.insert(a.id).second) {
                fail("素材IDが重複しています");
            }
            a.path = fromUtf8(aj.at("path").get<std::string>()).make_preferred();
            if (aj.contains("info") && !aj.at("info").is_null()) {
                a.info = infoFromJson(aj.at("info"));
            }
            std::error_code ec;
            if (!fs::is_regular_file(a.path, ec) && !baseDir.empty() && aj.contains("relativePath") &&
                aj.at("relativePath").is_string()) {
                fs::path candidate =
                    (baseDir / fromUtf8(aj.at("relativePath").get<std::string>())).lexically_normal();
                if (fs::is_regular_file(candidate, ec)) {
                    result.warnings.push_back("素材の場所をプロジェクトからの相対パスで見つけました: " + utf8(candidate));
                    a.path = candidate.make_preferred();
                }
            }
            a.status = fs::is_regular_file(a.path, ec) ? AssetStatus::Analyzing : AssetStatus::Missing;
            data.assets.push_back(std::move(a));
        }

        for (const auto& sj : doc.at("scenes")) {
            Scene s;
            s.id = parseId(sj.at("id"), "シーン");
            s.name = sj.value("name", "");
            for (const auto& tj : sj.at("tracks")) {
                s.timeline.tracks.push_back(trackFromJson(tj));
            }
            // Clips pointing at unknown assets cannot be shown: drop them, but say so.
            for (auto& t : s.timeline.tracks) {
                const auto before = t.clips.size();
                std::erase_if(t.clips, [&](const Clip& c) { return c.asset && !assetIds.count(*c.asset); });
                if (t.clips.size() != before) {
                    result.warnings.push_back("存在しない素材を参照するクリップを " +
                                              std::to_string(before - t.clips.size()) + " 個取り除きました");
                }
            }
            if (auto r = validateTimeline(s.timeline); !r) {
                fail("タイムラインが壊れています: " + r.error);
            }
            data.scenes.push_back(std::move(s));
        }
        if (data.scenes.empty()) {
            fail("シーンがありません");
        }
        result.data = std::move(data);
    } catch (const FormatError& e) {
        result.error = e.message;
    } catch (const json::exception& e) {
        result.error = std::string("ファイルの形式が正しくありません: ") + e.what();
    }
    return result;
}

std::string saveProjectFile(const Project& project, const fs::path& file)
{
    const std::string text = serializeProject(project, file);
    fs::path tmp = file;
    tmp += ".saving";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return "ファイルを書き込めません: " + utf8(file);
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            std::error_code ec;
            fs::remove(tmp, ec);
            return "書き込み中にエラーが発生しました（ディスクの空き容量を確認してください）";
        }
    }
    std::error_code ec;
    fs::rename(tmp, file, ec); // replaces an existing file
    if (ec) {
        fs::remove(tmp, ec);
        return "保存先を置き換えられません: " + ec.message();
    }
    return {};
}

LoadResult loadProjectFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        LoadResult r;
        r.error = "ファイルを開けません: " + utf8(file);
        return r;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return parseProject(ss.str(), file);
}

} // namespace destiny::model
