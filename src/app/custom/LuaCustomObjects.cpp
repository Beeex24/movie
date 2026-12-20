#include "LuaCustomObjects.h"

#include "destiny/model/EffectRegistry.h"

#include <QCoreApplication>
#include <QFont>
#include <QPainterPath>
#include <QRadialGradient>
#include <QStandardPaths>
#include <QString>

// Lua is compiled as C++ (third_party/lua): no extern "C".
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace destiny::ui {

using model::EffectParamInfo;
using model::EffectParamType;

namespace {

std::string trim(std::string s)
{
    const auto b = s.find_first_not_of(" \t\r");
    const auto e = s.find_last_not_of(" \t\r");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == sep) {
            out.push_back(trim(cur));
            cur.clear();
        } else {
            cur += ch;
        }
    }
    out.push_back(trim(cur));
    return out;
}

bool toNumber(const std::string& s, double* out)
{
    if (s.empty()) {
        return false;
    }
    char* end = nullptr;
    const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    const double v = hex ? static_cast<double>(std::strtoull(s.c_str() + 2, &end, 16)) : std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) {
        return false;
    }
    *out = v;
    return true;
}

std::string readFile(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("スクリプトを読めません: " + file.filename().string());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

std::optional<ScriptHeader> parseScriptHeader(const std::string& source, const std::string& fileStem,
                                              std::string* error)
{
    ScriptHeader h;
    h.info.type = "script." + fileStem;
    h.info.name = fileStem;
    h.info.version = 1;
    h.info.category = model::EffectCategory::Other;
    h.info.target = model::EffectTarget::Generator;
    auto fail = [&](const std::string& line, const std::string& why) {
        if (error) {
            *error = why + "：" + line;
        }
        return std::nullopt;
    };
    std::istringstream lines(source);
    std::string line;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (line.rfind("--@", 0) != 0) {
            continue;
        }
        const std::string body = line.substr(3);
        const auto space = body.find_first_of(" \t");
        const std::string word = body.substr(0, space);
        const std::string rest = space == std::string::npos ? std::string() : trim(body.substr(space + 1));
        const auto f = split(rest, ',');
        EffectParamInfo p;
        auto keyLabel = [&]() {
            p.key = f.size() > 0 ? f[0] : "";
            p.label = f.size() > 1 ? f[1] : p.key;
        };
        if (word == "name") {
            if (!rest.empty()) {
                h.info.name = rest;
            }
        } else if (word == "desc") {
            h.info.description = rest;
        } else if (word == "track" || word == "int") {
            keyLabel();
            p.type = word == "int" ? EffectParamType::Integer : EffectParamType::Number;
            if (f.size() < 5 || !toNumber(f[2], &p.min) || !toNumber(f[3], &p.max) || !toNumber(f[4], &p.defaultValue)) {
                return fail(line, "--@" + word + " は「キー,表示名,最小,最大,初期値」で書いてください");
            }
            double decimals = 0;
            if (f.size() > 5 && toNumber(f[5], &decimals)) {
                p.decimals = std::clamp(static_cast<int>(decimals), 0, 6);
            }
            p.step = p.decimals > 0 ? std::pow(10.0, -p.decimals) : 1.0;
            h.info.params.push_back(p);
        } else if (word == "check") {
            keyLabel();
            p.type = EffectParamType::Bool;
            p.max = 1;
            double v = 0;
            p.defaultValue = f.size() > 2 && toNumber(f[2], &v) && v != 0 ? 1.0 : 0.0;
            p.animatable = false;
            h.info.params.push_back(p);
        } else if (word == "color") {
            keyLabel();
            p.type = EffectParamType::Color;
            p.max = 4294967295.0;
            double v = 0xFFFFFF;
            if (f.size() > 2 && !toNumber(f[2], &v)) {
                return fail(line, "色は 0xRRGGBB で書いてください");
            }
            const bool withAlpha = f.size() > 2 && f[2].size() > 8; // 0xRRGGBBAA
            p.defaultValue = withAlpha ? v : v * 256.0 + 255.0;
            p.animatable = false;
            h.info.params.push_back(p);
        } else if (word == "choice") {
            keyLabel();
            p.type = EffectParamType::Choice;
            double def = 0;
            if (f.size() < 4 || !toNumber(f[2], &def)) {
                return fail(line, "--@choice は「キー,表示名,初期の番号,選択肢1|選択肢2」で書いてください");
            }
            for (auto& c : split(f[3], '|')) {
                p.choices.push_back(c);
            }
            p.max = static_cast<double>(p.choices.size()) - 1;
            p.defaultValue = def;
            p.animatable = false;
            h.info.params.push_back(p);
        } else if (word == "text") {
            keyLabel();
            p.type = EffectParamType::Text;
            // The default may contain commas.
            const auto second = rest.find(',', rest.find(',') + 1);
            p.defaultText = second == std::string::npos ? "" : trim(rest.substr(second + 1));
            p.animatable = false;
            h.info.params.push_back(p);
        } else if (word == "point") {
            keyLabel();
            p.type = EffectParamType::Point;
            p.min = -100000;
            p.max = 100000;
            if (f.size() < 4 || !toNumber(f[2], &p.defaultValue) || !toNumber(f[3], &p.defaultY)) {
                return fail(line, "--@point は「キー,表示名,X,Y」で書いてください");
            }
            p.ui = model::ParamUi::SpinBox;
            h.info.params.push_back(p);
        } else if (word == "size") {
            if (rest == "canvas" || rest.empty()) {
                h.canvasSize = true;
            } else if (f.size() == 2 && toNumber(f[0], &h.width) && toNumber(f[1], &h.height) && h.width > 0 &&
                       h.height > 0 && h.width <= 20000 && h.height <= 20000) {
                h.canvasSize = false;
            } else {
                return fail(line, "--@size は canvas か「幅,高さ」で書いてください");
            }
        } else if (word == "trail") {
            h.info.generatorTrail = true;
        } else if (word == "camera") {
            h.info.generatorCamera = true;
        } else {
            return fail(line, "不明な指定です");
        }
    }
    if (std::string err = model::validateEffectInfo(h.info); !err.empty()) {
        if (error) {
            *error = err;
        }
        return std::nullopt;
    }
    return h;
}

// ---- running a script -------------------------------------------------------------------

namespace {

/// Per call: memory and time used, the painter.
struct RunState {
    std::size_t bytes = 0;
    long long instructions = 0;
    QPainter* painter = nullptr;
    QColor color = Qt::white;
    double lineWidth = 2.0;
    const GeneratorInput* in = nullptr;
    std::uint64_t seed = 0;
    bool cameraSpace = false;
};

RunState& state(lua_State* L)
{
    return **static_cast<RunState**>(lua_getextraspace(L));
}

void* allocate(void* ud, void* ptr, std::size_t osize, std::size_t nsize)
{
    auto* s = static_cast<RunState*>(ud);
    const std::size_t old = ptr ? osize : 0; // osize is a type tag when ptr is null
    if (nsize == 0) {
        std::free(ptr);
        s->bytes -= old;
        return nullptr;
    }
    if (s->bytes - old + nsize > kScriptMemoryLimit) {
        return nullptr; // Lua raises "not enough memory"
    }
    void* p = std::realloc(ptr, nsize);
    if (p) {
        s->bytes = s->bytes - old + nsize;
    }
    return p;
}

void countHook(lua_State* L, lua_Debug*)
{
    RunState& s = state(L);
    s.instructions += 10000;
    if (s.instructions > kScriptInstructionLimit) {
        luaL_error(L, "処理が長すぎます（1 フレームの上限を超えました）");
    }
}

QPainter& painter(lua_State* L)
{
    return *state(L).painter;
}

bool optFill(lua_State* L, int index)
{
    return lua_isnoneornil(L, index) ? true : lua_toboolean(L, index) != 0;
}

void applyStyle(lua_State* L, bool fill)
{
    RunState& s = state(L);
    QPainter& p = *s.painter;
    if (fill) {
        p.setPen(Qt::NoPen);
        p.setBrush(s.color);
    } else {
        p.setPen(QPen(s.color, s.lineWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
    }
}

std::vector<QPointF> points(lua_State* L, int index)
{
    luaL_checktype(L, index, LUA_TTABLE);
    std::vector<QPointF> pts;
    const lua_Integer n = luaL_len(L, index);
    for (lua_Integer i = 1; i + 1 <= n; i += 2) {
        lua_geti(L, index, i);
        lua_geti(L, index, i + 1);
        pts.emplace_back(luaL_checknumber(L, -2), luaL_checknumber(L, -1));
        lua_pop(L, 2);
    }
    return pts;
}

// c:color(rgb [, alpha])
int fColor(lua_State* L)
{
    const auto rgb = static_cast<std::uint32_t>(luaL_checkinteger(L, 2)) & 0xFFFFFFu;
    const double a = luaL_optnumber(L, 3, 1.0);
    QColor c(static_cast<int>(rgb >> 16), static_cast<int>((rgb >> 8) & 0xFF), static_cast<int>(rgb & 0xFF));
    c.setAlphaF(static_cast<float>(std::clamp(a, 0.0, 1.0)));
    state(L).color = c;
    return 0;
}

int fWidth(lua_State* L)
{
    state(L).lineWidth = std::clamp(luaL_checknumber(L, 2), 0.0, 10000.0);
    return 0;
}

int fLine(lua_State* L)
{
    applyStyle(L, false);
    painter(L).drawLine(QPointF(luaL_checknumber(L, 2), luaL_checknumber(L, 3)),
                        QPointF(luaL_checknumber(L, 4), luaL_checknumber(L, 5)));
    return 0;
}

int fLines(lua_State* L)
{
    const auto pts = points(L, 2);
    applyStyle(L, false);
    painter(L).drawPolyline(pts.data(), static_cast<int>(pts.size()));
    return 0;
}

int fRect(lua_State* L)
{
    applyStyle(L, optFill(L, 6));
    painter(L).drawRect(QRectF(luaL_checknumber(L, 2), luaL_checknumber(L, 3), luaL_checknumber(L, 4),
                               luaL_checknumber(L, 5)));
    return 0;
}

int fCircle(lua_State* L)
{
    applyStyle(L, optFill(L, 5));
    const double r = luaL_checknumber(L, 4);
    painter(L).drawEllipse(QPointF(luaL_checknumber(L, 2), luaL_checknumber(L, 3)), r, r);
    return 0;
}

int fEllipse(lua_State* L)
{
    applyStyle(L, optFill(L, 6));
    painter(L).drawEllipse(QPointF(luaL_checknumber(L, 2), luaL_checknumber(L, 3)), luaL_checknumber(L, 4),
                           luaL_checknumber(L, 5));
    return 0;
}

int fPolygon(lua_State* L)
{
    const auto pts = points(L, 2);
    applyStyle(L, optFill(L, 3));
    painter(L).drawPolygon(pts.data(), static_cast<int>(pts.size()));
    return 0;
}

// c:glow(x, y, r): a soft dot in the current colour
int fGlow(lua_State* L)
{
    const QPointF c(luaL_checknumber(L, 2), luaL_checknumber(L, 3));
    const double r = luaL_checknumber(L, 4);
    QColor col = state(L).color;
    QRadialGradient g(c, r);
    g.setColorAt(0.0, col);
    col.setAlpha(0);
    g.setColorAt(1.0, col);
    QPainter& p = painter(L);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(c, r, r);
    return 0;
}

// c:text(s, x, y [, size [, align]])
int fText(lua_State* L)
{
    const QString s = QString::fromUtf8(luaL_checkstring(L, 2));
    const QPointF at(luaL_checknumber(L, 3), luaL_checknumber(L, 4));
    const double size = std::clamp(luaL_optnumber(L, 5, 40.0), 1.0, 2000.0);
    const std::string align = luaL_optstring(L, 6, "center");
    QFont f;
    f.setFamilies({QStringLiteral("Yu Gothic UI"), QStringLiteral("Meiryo"), QStringLiteral("Noto Sans CJK JP")});
    f.setPixelSize(100);
    QPainterPath path;
    path.addText(0, 0, f, s);
    const QRectF b = path.boundingRect();
    const double k = size / 100.0;
    double x = at.x() - b.center().x() * k;
    if (align == "left") {
        x = at.x() - b.left() * k;
    } else if (align == "right") {
        x = at.x() - b.right() * k;
    }
    QPainter& p = painter(L);
    p.save();
    p.translate(x, at.y() - b.center().y() * k);
    p.scale(k, k);
    p.setPen(Qt::NoPen);
    p.setBrush(state(L).color);
    p.drawPath(path);
    p.restore();
    return 0;
}

int fPush(lua_State* L)
{
    painter(L).save();
    return 0;
}

int fPop(lua_State* L)
{
    painter(L).restore();
    return 0;
}

int fTranslate(lua_State* L)
{
    painter(L).translate(luaL_checknumber(L, 2), luaL_checknumber(L, 3));
    return 0;
}

int fRotate(lua_State* L)
{
    painter(L).rotate(luaL_checknumber(L, 2));
    return 0;
}

int fScale(lua_State* L)
{
    const double sx = luaL_checknumber(L, 2);
    painter(L).scale(sx, luaL_optnumber(L, 3, sx));
    return 0;
}

// c:blend("add" | "normal")
int fBlend(lua_State* L)
{
    const std::string mode = luaL_checkstring(L, 2);
    painter(L).setCompositionMode(mode == "add" ? QPainter::CompositionMode_Plus : QPainter::CompositionMode_SourceOver);
    return 0;
}

int fClear(lua_State* L)
{
    QPainter& p = painter(L);
    p.save();
    p.resetTransform();
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.fillRect(QRect(0, 0, p.device()->width(), p.device()->height()), Qt::transparent);
    p.restore();
    return 0;
}

// c:rand(min, max [, seed [, frame]]) -> integer (AviUtl's rand)
int fRand(lua_State* L)
{
    const lua_Integer lo = luaL_checkinteger(L, 2);
    const lua_Integer hi = luaL_checkinteger(L, 3);
    const lua_Integer seed = luaL_optinteger(L, 4, 0);
    const lua_Integer frame = luaL_optinteger(L, 5, state(L).in->frame.localFrame);
    const double r = hash01(state(L).seed ^ (static_cast<std::uint64_t>(seed) * 0x9E3779B97F4A7C15ull), frame, seed);
    const lua_Integer span = std::max<lua_Integer>(0, hi - lo);
    lua_pushinteger(L, lo + std::min<lua_Integer>(span, static_cast<lua_Integer>(std::floor(r * static_cast<double>(span + 1)))));
    return 1;
}

// c:random(a [, b]) -> [0, 1), the same for the same a, b
int fRandom(lua_State* L)
{
    lua_pushnumber(L, hash01(state(L).seed, luaL_checkinteger(L, 2), luaL_optinteger(L, 3, 0)));
    return 1;
}

// c:noise(x [, y [, z]]) -> 0..1
int fNoise(lua_State* L)
{
    lua_pushnumber(L, valueNoise(luaL_checknumber(L, 2), luaL_optnumber(L, 3, 0.0), luaL_optnumber(L, 4, 0.0),
                                 state(L).seed));
    return 1;
}

// c:project(x, y, z) -> sx, sy, scale: where an offset from the object (project
// pixels) appears on the picture, and how much a pixel there is enlarged.
int fProject(lua_State* L)
{
    const double x = luaL_checknumber(L, 2), y = luaL_checknumber(L, 3), z = luaL_optnumber(L, 4, 0.0);
    const GeneratorInput& in = *state(L).in;
    if (const auto& cam = in.frame.camera) {
        const double s = in.frame.canvasScale;
        const render::Vec3 world{cam->position.x + x * s, cam->position.y + y * s, cam->position.z + z * s};
        const render::Vec3 eye = cam->view.transformPoint(world);
        const auto pt = render::projectPoint(cam->projection, eye);
        const auto edge = render::projectPoint(cam->projection, render::Vec3{eye.x + s, eye.y, eye.z});
        if (!pt || !edge) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushnumber(L, (*pt)[0] - in.frame.canvasWidth / 2.0);
        lua_pushnumber(L, (*pt)[1] - in.frame.canvasHeight / 2.0);
        lua_pushnumber(L, std::hypot((*edge)[0] - (*pt)[0], (*edge)[1] - (*pt)[1]));
        return 3;
    }
    const double k = 1000.0 / std::max(50.0, 1000.0 + z);
    lua_pushnumber(L, x * k);
    lua_pushnumber(L, y * k);
    lua_pushnumber(L, k);
    return 3;
}

void setNumber(lua_State* L, const char* name, double v)
{
    lua_pushnumber(L, v);
    lua_setfield(L, -2, name);
}

/// The table `c` given to draw(c).
void pushContext(lua_State* L, const ScriptHeader& header, const GeneratorInput& in, double halfW, double halfH)
{
    lua_newtable(L);
    const auto& g = in.frame;
    setNumber(L, "width", 2 * halfW);
    setNumber(L, "height", 2 * halfH);
    setNumber(L, "scale", in.scaleX);
    lua_pushinteger(L, static_cast<lua_Integer>(g.localFrame));
    lua_setfield(L, -2, "frame");
    lua_pushinteger(L, static_cast<lua_Integer>(g.duration));
    lua_setfield(L, -2, "duration");
    setNumber(L, "fps", g.fps);
    setNumber(L, "time", in.seconds());
    setNumber(L, "progress", g.duration > 1 ? static_cast<double>(g.localFrame) / static_cast<double>(g.duration - 1) : 0.0);
    setNumber(L, "screenWidth", g.projectWidth);
    setNumber(L, "screenHeight", g.projectHeight);
    lua_pushboolean(L, g.camera.has_value());
    lua_setfield(L, -2, "camera");
    lua_pushboolean(L, in.draft);
    lua_setfield(L, -2, "draft");
    // Values: numbers (colours as 0xRRGGBB, check boxes as true / false), texts as strings.
    lua_newtable(L);
    for (const auto& p : header.info.params) {
        switch (p.type) {
        case EffectParamType::Text: lua_pushstring(L, in.values.textValue(p.key, p.defaultText).c_str()); break;
        case EffectParamType::Bool: lua_pushboolean(L, in.values.value(p.key, p.defaultValue) > 0.5); break;
        case EffectParamType::Color:
            lua_pushinteger(L, static_cast<lua_Integer>(static_cast<std::uint32_t>(in.values.value(p.key, p.defaultValue)) >> 8));
            break;
        case EffectParamType::Integer:
        case EffectParamType::Choice:
            lua_pushinteger(L, static_cast<lua_Integer>(std::llround(in.values.value(p.key, p.defaultValue))));
            break;
        case EffectParamType::Point:
            lua_newtable(L);
            setNumber(L, "x", in.values.value(p.key + ".x", p.defaultValue));
            setNumber(L, "y", in.values.value(p.key + ".y", p.defaultY));
            break;
        case EffectParamType::Number: lua_pushnumber(L, in.values.value(p.key, p.defaultValue)); break;
        }
        lua_setfield(L, -2, p.key.c_str());
    }
    lua_setfield(L, -2, "p");
    // Trail: { {x=, y=, z=}, ... } oldest first.
    lua_newtable(L);
    for (std::size_t i = 0; i < g.trail.size(); ++i) {
        lua_newtable(L);
        setNumber(L, "x", g.trail[i][0]);
        setNumber(L, "y", g.trail[i][1]);
        setNumber(L, "z", g.trail[i][2]);
        lua_seti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_setfield(L, -2, "trail");
    static const luaL_Reg methods[] = {
        {"color", fColor},     {"lineWidth", fWidth},   {"line", fLine},       {"lines", fLines},     {"rect", fRect},
        {"circle", fCircle},   {"ellipse", fEllipse}, {"polygon", fPolygon}, {"glow", fGlow},     {"text", fText},
        {"push", fPush},       {"pop", fPop},       {"translate", fTranslate}, {"rotate", fRotate}, {"scaleBy", fScale},
        {"blend", fBlend},     {"clear", fClear},   {"rand", fRand},       {"random", fRandom},   {"noise", fNoise},
        {"project", fProject}, {nullptr, nullptr},
    };
    luaL_setfuncs(L, methods, 0);
}

/// Script sources by file, reloaded when the file changes.
struct SourceCache {
    std::mutex mutex;
    std::map<std::filesystem::path, std::pair<std::filesystem::file_time_type, std::string>> files;
};

std::string sourceOf(const std::filesystem::path& file)
{
    static SourceCache cache;
    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(file, ec);
    const std::lock_guard lock(cache.mutex);
    auto it = cache.files.find(file);
    if (it == cache.files.end() || ec || it->second.first != stamp) {
        cache.files[file] = {stamp, readFile(file)};
        it = cache.files.find(file);
    }
    return it->second.second;
}

/// Owns a lua_State.
struct LuaState {
    lua_State* L = nullptr;
    ~LuaState()
    {
        if (L) {
            lua_close(L);
        }
    }
};

} // namespace

RgbaImage runCustomObjectScript(const std::filesystem::path& file, const ScriptHeader& header, const GeneratorInput& in)
{
    const std::string source = sourceOf(file);
    const bool camera = in.frame.camera.has_value();
    const double halfW = camera ? in.frame.canvasWidth / 2.0 : header.canvasSize ? in.frame.projectWidth / 2.0 : header.width / 2.0;
    const double halfH =
        camera ? in.frame.canvasHeight / 2.0 : header.canvasSize ? in.frame.projectHeight / 2.0 : header.height / 2.0;
    GeneratorCanvas canvas(halfW, halfH, camera ? 1.0 : in.scaleX, camera ? 1.0 : in.scaleY);

    RunState run;
    run.painter = &canvas.painter();
    run.in = &in;
    run.seed = in.seed ^ 0x5DEECE66Dull;
    run.cameraSpace = camera;
    RunState* runPtr = &run;
    LuaState ls;
    ls.L = lua_newstate(allocate, &run);
    if (!ls.L) {
        throw std::runtime_error("スクリプトを開始できません（メモリ不足）");
    }
    lua_State* L = ls.L;
    *static_cast<RunState**>(lua_getextraspace(L)) = runPtr;
    lua_sethook(L, countHook, LUA_MASKCOUNT, 10000);
    // Sandbox: only base, math, string, table and utf8; no files, OS or loading.
    static const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base},
                                    {LUA_MATHLIBNAME, luaopen_math},
                                    {LUA_STRLIBNAME, luaopen_string},
                                    {LUA_TABLIBNAME, luaopen_table},
                                    {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (const auto& lib : libs) {
        luaL_requiref(L, lib.name, lib.func, 1);
        lua_pop(L, 1);
    }
    for (const char* name : {"dofile", "loadfile", "load", "require", "print"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    lua_getglobal(L, LUA_STRLIBNAME);
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);

    const std::string chunk = "@" + file.filename().string();
    auto check = [&](int status) {
        if (status != LUA_OK) {
            const char* msg = lua_tostring(L, -1);
            throw std::runtime_error(msg ? msg : "スクリプトのエラー");
        }
    };
    check(luaL_loadbufferx(L, source.data(), source.size(), chunk.c_str(), "t")); // text only, no bytecode
    check(lua_pcall(L, 0, 0, 0));
    if (lua_getglobal(L, "draw") != LUA_TFUNCTION) {
        throw std::runtime_error("draw(c) 関数がありません");
    }
    pushContext(L, header, in, halfW, halfH);
    check(lua_pcall(L, 1, 0, 0));
    return canvas.finish();
}

ScriptLoadReport loadCustomObjectScripts(const std::filesystem::path& folder)
{
    ScriptLoadReport report;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        return report;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".lua") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
        const std::string stem = QString::fromStdU16String(file.stem().u16string()).toStdString();
        const std::string name = QString::fromStdU16String(file.filename().u16string()).toStdString();
        if (model::findEffectInfo("script." + stem)) {
            continue; // already registered (same name in another folder, or loaded before)
        }
        try {
            std::string error;
            auto header = parseScriptHeader(readFile(file), stem, &error);
            if (!header) {
                report.errors.push_back(name + ": " + error);
                continue;
            }
            const ScriptHeader h = *header;
            const std::string type = h.info.type;
            if (std::string err = registerGenerator(header->info, [file, h](const GeneratorInput& in) {
                    return runCustomObjectScript(file, h, in);
                });
                !err.empty()) {
                report.errors.push_back(name + ": " + err);
                continue;
            }
            report.loaded.push_back(type);
        } catch (const std::exception& e) {
            report.errors.push_back(name + ": " + e.what());
        }
    }
    return report;
}

std::filesystem::path userScriptFolder()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    std::filesystem::path p = std::filesystem::path(base.toStdU16String()) / "scripts";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::vector<std::filesystem::path> customObjectScriptFolders()
{
    std::vector<std::filesystem::path> out;
    if (const char* extra = std::getenv("DESTINY_SCRIPT_DIR"); extra && *extra) {
        out.emplace_back(extra);
    }
    if (QCoreApplication::instance()) {
        out.push_back(std::filesystem::path(QCoreApplication::applicationDirPath().toStdU16String()) / "scripts");
    }
    out.push_back(userScriptFolder());
    return out;
}

} // namespace destiny::ui
