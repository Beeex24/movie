#include "destiny/render/Expression.h"

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace destiny::render {

namespace {

constexpr std::size_t kMemoryLimit = 32u * 1024u * 1024u;
constexpr long kInstructionLimit = 2'000'000;
constexpr std::size_t kCacheLimit = 512;

struct Call {
    const ExpressionInput* input = nullptr;
    long instructions = 0;
    std::uint64_t randomState = 0;
};

struct Interpreter {
    lua_State* L = nullptr;
    std::size_t memory = 0;
    Call* call = nullptr;
    /// Compiled functions by source text (registry references).
    std::unordered_map<std::string, int> cache;
    std::unordered_map<std::string, std::string> errors; ///< sources that do not compile
    bool broken = false; ///< ran out of memory: replaced before the next use

    Interpreter();
    ~Interpreter()
    {
        if (L) {
            lua_close(L);
        }
    }
    Interpreter(const Interpreter&) = delete;
    Interpreter& operator=(const Interpreter&) = delete;
};

void* allocate(void* ud, void* ptr, std::size_t osize, std::size_t nsize)
{
    auto* in = static_cast<Interpreter*>(ud);
    const std::size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        std::free(ptr);
        in->memory -= old;
        return nullptr;
    }
    if (in->memory - old + nsize > kMemoryLimit) {
        return nullptr; // Lua raises "not enough memory"
    }
    void* p = std::realloc(ptr, nsize);
    if (p) {
        in->memory = in->memory - old + nsize;
    }
    return p;
}

Interpreter& self(lua_State* L)
{
    void* ud = nullptr;
    lua_getallocf(L, &ud);
    return *static_cast<Interpreter*>(ud);
}

const ExpressionInput& input(lua_State* L)
{
    Interpreter& in = self(L);
    if (!in.call || !in.call->input) {
        luaL_error(L, "no expression is running");
    }
    return *in.call->input;
}

void hook(lua_State* L, lua_Debug*)
{
    Interpreter& in = self(L);
    if (in.call) {
        in.call->instructions += 1000;
        if (in.call->instructions > kInstructionLimit) {
            luaL_error(L, "時間がかかりすぎます（無限ループの可能性）");
        }
    }
}

double hash01(std::uint64_t seed, std::uint64_t a)
{
    std::uint64_t h = seed ^ (a * 0x9E3779B97F4A7C15ull);
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return static_cast<double>(h >> 11) / 9007199254740992.0;
}

/// Smooth 1D noise in about -1..1 (gradient noise).
double noise1(double x, std::uint64_t seed)
{
    const double f = std::floor(x);
    const double t = x - f;
    const auto i = static_cast<std::int64_t>(f);
    const double g0 = hash01(seed, static_cast<std::uint64_t>(i)) * 2 - 1;
    const double g1 = hash01(seed, static_cast<std::uint64_t>(i + 1)) * 2 - 1;
    const double u = t * t * t * (t * (t * 6 - 15) + 10);
    return std::clamp((g0 * t + (g1 * (t - 1) - g0 * t) * u) * 2.0, -1.0, 1.0);
}

double num(lua_State* L, int i, double fallback)
{
    return lua_isnoneornil(L, i) ? fallback : luaL_checknumber(L, i);
}

int fWiggle(lua_State* L)
{
    const ExpressionInput& in = input(L);
    const double freq = luaL_checknumber(L, 1);
    const double amp = luaL_checknumber(L, 2);
    const int octaves = std::clamp(static_cast<int>(num(L, 3, 1)), 1, 10);
    const double mult = num(L, 4, 0.5);
    const double t = (lua_isnoneornil(L, 5) ? in.localFrame / in.fps : luaL_checknumber(L, 5)) * freq;
    double sum = 0, a = 1, norm = 0, f = 1;
    for (int o = 0; o < octaves; ++o) {
        sum += a * noise1(t * f, in.seed + static_cast<std::uint64_t>(o) * std::uint64_t{0x51ED27});
        norm += a;
        a *= mult;
        f *= 2;
    }
    lua_pushnumber(L, in.value + amp * (norm > 0 ? sum / norm : 0));
    return 1;
}

int fNoise(lua_State* L)
{
    const ExpressionInput& in = input(L);
    lua_pushnumber(L, noise1(luaL_checknumber(L, 1), in.seed ^ std::uint64_t{0xA5A5A5A5}));
    return 1;
}

int fRandom(lua_State* L)
{
    Interpreter& it = self(L);
    const ExpressionInput& in = input(L);
    // Different for each frame and each call, the same on every render.
    const double r = hash01(in.seed ^ static_cast<std::uint64_t>(std::llround(in.localFrame) + 1) * std::uint64_t{0x2545F4914F6CDD1D},
                            ++it.call->randomState);
    const int n = lua_gettop(L);
    if (n == 0) {
        lua_pushnumber(L, r);
    } else if (n == 1) {
        lua_pushnumber(L, r * luaL_checknumber(L, 1));
    } else {
        const double a = luaL_checknumber(L, 1), b = luaL_checknumber(L, 2);
        lua_pushnumber(L, a + (b - a) * r);
    }
    return 1;
}

int fValueAtTime(lua_State* L)
{
    const ExpressionInput& in = input(L);
    const double t = luaL_checknumber(L, 1);
    lua_pushnumber(L, in.valueAtFrame ? in.valueAtFrame(t * in.fps) : in.value);
    return 1;
}

double looped(const ExpressionInput& in, const char* type, bool out)
{
    if (!in.keyRange || !in.valueAtFrame) {
        return in.value;
    }
    const double first = in.keyRange->first, last = in.keyRange->second;
    const double f = in.localFrame;
    const double span = last - first;
    if (span <= 0 || (out && f <= last) || (!out && f >= first)) {
        return in.value;
    }
    const std::string kind = type ? type : "cycle";
    if (kind == "continue") {
        const double edge = out ? last : first;
        const double slope = out ? in.valueAtFrame(last) - in.valueAtFrame(last - 1)
                                 : in.valueAtFrame(first + 1) - in.valueAtFrame(first);
        return in.valueAtFrame(edge) + slope * (f - edge);
    }
    const double d = out ? f - first : last - f; // distance into the loop region
    const double n = std::floor(d / span);
    double phase = d - n * span;
    if (kind == "pingpong" && static_cast<std::int64_t>(n) % 2 == 1) {
        phase = span - phase;
    }
    const double at = out ? first + phase : last - phase;
    double v = in.valueAtFrame(at);
    if (kind == "offset") {
        const double step = in.valueAtFrame(last) - in.valueAtFrame(first);
        v += (out ? n : -n) * step;
    }
    return v;
}

int fLoopOut(lua_State* L)
{
    lua_pushnumber(L, looped(input(L), luaL_optstring(L, 1, "cycle"), true));
    return 1;
}

int fLoopIn(lua_State* L)
{
    lua_pushnumber(L, looped(input(L), luaL_optstring(L, 1, "cycle"), false));
    return 1;
}

/// linear / ease: (t, v1, v2) with t 0..1, or (t, tMin, tMax, v1, v2).
int interpolate(lua_State* L, int curve)
{
    const double t = luaL_checknumber(L, 1);
    double u, v1, v2;
    if (lua_gettop(L) >= 5) {
        const double a = luaL_checknumber(L, 2), b = luaL_checknumber(L, 3);
        v1 = luaL_checknumber(L, 4);
        v2 = luaL_checknumber(L, 5);
        u = b != a ? (t - a) / (b - a) : (t >= b ? 1.0 : 0.0);
    } else {
        v1 = luaL_checknumber(L, 2);
        v2 = luaL_checknumber(L, 3);
        u = t;
    }
    u = std::clamp(u, 0.0, 1.0);
    switch (curve) {
    case 1: u = u * u * (3 - 2 * u); break; // ease
    case 2: u = u * u; break;               // easeIn
    case 3: u = 1 - (1 - u) * (1 - u); break; // easeOut
    default: break;
    }
    lua_pushnumber(L, v1 + (v2 - v1) * u);
    return 1;
}
int fLinear(lua_State* L) { return interpolate(L, 0); }
int fEase(lua_State* L) { return interpolate(L, 1); }
int fEaseIn(lua_State* L) { return interpolate(L, 2); }
int fEaseOut(lua_State* L) { return interpolate(L, 3); }

int fClamp(lua_State* L)
{
    const double v = luaL_checknumber(L, 1), a = luaL_checknumber(L, 2), b = luaL_checknumber(L, 3);
    lua_pushnumber(L, std::clamp(v, std::min(a, b), std::max(a, b)));
    return 1;
}

int fGet(lua_State* L)
{
    const ExpressionInput& in = input(L);
    std::string path = luaL_checkstring(L, 1);
    // Short names for the placement values.
    static const std::pair<const char*, const char*> aliases[] = {
        {"x", "transform.x"}, {"y", "transform.y"}, {"z", "transform.z"}, {"rotation", "transform.rotation"},
        {"scaleX", "transform.scaleX"}, {"scaleY", "transform.scaleY"}, {"opacity", "transform.opacity"},
    };
    for (const auto& [shortName, full] : aliases) {
        if (path == shortName) {
            path = full;
        }
    }
    const std::optional<double> v = in.other ? in.other(path) : std::nullopt;
    if (!v) {
        return luaL_error(L, "値が見つかりません: %s", path.c_str());
    }
    lua_pushnumber(L, *v);
    return 1;
}

int fDeg(lua_State* L)
{
    lua_pushnumber(L, luaL_checknumber(L, 1) * 180.0 / 3.14159265358979323846);
    return 1;
}

int fRad(lua_State* L)
{
    lua_pushnumber(L, luaL_checknumber(L, 1) * 3.14159265358979323846 / 180.0);
    return 1;
}

Interpreter::Interpreter()
{
    L = lua_newstate(&allocate, this);
    if (!L) {
        return;
    }
    // A small, safe library: base (without file and code loading), math, string, table.
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_settop(L, 0);
    for (const char* name : {"dofile", "loadfile", "load", "require", "collectgarbage", "print", "rawset", "rawget",
                             "setmetatable", "getmetatable"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    const luaL_Reg functions[] = {
        {"wiggle", fWiggle}, {"noise", fNoise}, {"random", fRandom}, {"valueAtTime", fValueAtTime},
        {"loopOut", fLoopOut}, {"loopIn", fLoopIn}, {"linear", fLinear}, {"ease", fEase}, {"easeIn", fEaseIn},
        {"easeOut", fEaseOut}, {"clamp", fClamp}, {"get", fGet}, {"radiansToDegrees", fDeg},
        {"degreesToRadians", fRad}, {nullptr, nullptr}};
    lua_pushglobaltable(L);
    luaL_setfuncs(L, functions, 0);
    lua_pop(L, 1);
    // Math without the "math." prefix.
    for (const char* name : {"sin", "cos", "tan", "asin", "acos", "atan", "abs", "floor", "ceil", "sqrt", "exp", "log",
                             "min", "max", "pi", "fmod"}) {
        lua_getglobal(L, LUA_MATHLIBNAME);
        lua_getfield(L, -1, name);
        lua_setglobal(L, name);
        lua_pop(L, 1);
    }
    lua_pushnil(L);
    lua_setglobal(L, "_G"); // the shared table cannot be reached and changed
    lua_sethook(L, &hook, LUA_MASKCOUNT, 1000);
}

Interpreter& interpreter()
{
    thread_local std::unique_ptr<Interpreter> in;
    if (!in || !in->L || in->broken || in->cache.size() > kCacheLimit) {
        in = std::make_unique<Interpreter>();
    }
    return *in;
}

/// Compiles (cached). On success pushes nothing and returns the reference.
std::optional<int> compiled(Interpreter& in, const std::string& code, std::string* error)
{
    if (const auto it = in.cache.find(code); it != in.cache.end()) {
        return it->second;
    }
    if (const auto it = in.errors.find(code); it != in.errors.end()) {
        *error = it->second;
        return std::nullopt;
    }
    lua_State* L = in.L;
    // An expression first ("time * 90"); otherwise statements with a return.
    const std::string asExpression = "return " + code;
    if (luaL_loadbufferx(L, asExpression.data(), asExpression.size(), "=エクスプレッション", "t") != LUA_OK) {
        lua_pop(L, 1);
        if (luaL_loadbufferx(L, code.data(), code.size(), "=エクスプレッション", "t") != LUA_OK) {
            *error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "構文エラー";
            lua_pop(L, 1);
            if (in.errors.size() > kCacheLimit) {
                in.errors.clear();
            }
            in.errors[code] = *error;
            return std::nullopt;
        }
    }
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    in.cache[code] = ref;
    return ref;
}

/// t[name] = v for the table on top of the stack.
void setField(lua_State* L, const char* name, double v)
{
    lua_pushnumber(L, v);
    lua_setfield(L, -2, name);
}

} // namespace

std::uint64_t expressionSeed(std::uint64_t clipSeed, const std::string& path) noexcept
{
    std::uint64_t h = clipSeed ^ 0xCBF29CE484222325ull;
    for (const char ch : path) {
        h ^= static_cast<unsigned char>(ch);
        h *= 0x100000001B3ull;
    }
    return h;
}

ExpressionResult runExpression(const std::string& code, const ExpressionInput& input)
{
    ExpressionResult out;
    out.value = input.value;
    Interpreter& in = interpreter();
    if (!in.L) {
        out.error = "エクスプレッションを実行できません";
        return out;
    }
    std::string error;
    const auto ref = compiled(in, code, &error);
    if (!ref) {
        out.error = error;
        return out;
    }
    lua_State* L = in.L;
    Call call;
    call.input = &input;
    in.call = &call;
    lua_rawgeti(L, LUA_REGISTRYINDEX, *ref);
    // A fresh environment per run: variables never leak between values or frames.
    lua_newtable(L);
    setField(L, "value", input.value);
    setField(L, "time", input.localFrame / input.fps);
    setField(L, "frame", input.localFrame);
    setField(L, "fps", input.fps);
    setField(L, "duration", input.durationFrames / input.fps);
    lua_newtable(L);
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setupvalue(L, -2, 1); // _ENV of the chunk
    const int status = lua_pcall(L, 0, 1, 0);
    in.call = nullptr;
    if (status != LUA_OK) {
        out.error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "実行エラー";
        lua_pop(L, 1);
        if (status == LUA_ERRMEM) {
            in.broken = true; // start over with a fresh interpreter next time
        }
        return out;
    }
    if (lua_isboolean(L, -1)) {
        out.value = lua_toboolean(L, -1) ? 1.0 : 0.0;
    } else if (lua_isnumber(L, -1)) {
        const double v = lua_tonumber(L, -1);
        if (std::isfinite(v)) {
            out.value = v;
        } else {
            out.error = "結果が数ではありません（無限大または NaN）";
        }
    } else {
        out.error = "結果が数ではありません";
    }
    lua_pop(L, 1);
    return out;
}

std::string checkExpression(const std::string& code)
{
    Interpreter& in = interpreter();
    if (!in.L) {
        return "エクスプレッションを実行できません";
    }
    std::string error;
    compiled(in, code, &error);
    return error;
}

} // namespace destiny::render
