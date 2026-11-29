#include "lua_runner.h"

// Ported from xteink-pokemon-game's src/activities/apps/lua/LuaRunner.cpp
// (itself from CrossSmudge, MIT): the same smudge.* API and behaviour, drawn
// with inkdesk's kit (LuaCanvas) and with a stricter sandbox.

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <vector>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include "peer_link.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

namespace {

constexpr char kCacheTag[4] = {'I', 'L', 'B', '1'};

LuaRunner* Self(lua_State* L) { return *static_cast<LuaRunner**>(lua_getextraspace(L)); }

uint32_t HashFile(const std::string& path, bool* ok) {
    FILE* f = std::fopen(path.c_str(), "rb");
    *ok = f != nullptr;
    uint32_t h = 2166136261u;
    if (!f) return h;
    unsigned char buf[512];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        for (size_t i = 0; i < n; ++i) h = (h ^ buf[i]) * 16777619u;
    }
    std::fclose(f);
    return h;
}

struct FileReader {
    FILE* f;
    char buf[512];
};

const char* ReadPiece(lua_State*, void* ud, size_t* size) {
    auto* r = static_cast<FileReader*>(ud);
    *size = std::fread(r->buf, 1, sizeof(r->buf), r->f);
    return *size > 0 ? r->buf : nullptr;
}

bool CacheCurrent(FILE* f, uint32_t hash) {
    unsigned char h[8];
    if (std::fread(h, 1, 8, f) != 8 || std::memcmp(h, kCacheTag, 4) != 0) return false;
    const uint32_t stored = h[4] | (h[5] << 8) | (h[6] << 16) | (static_cast<uint32_t>(h[7]) << 24);
    return stored == hash;
}

int DumpPiece(lua_State*, const void* p, size_t sz, void* ud) {
    return std::fwrite(p, 1, sz, static_cast<FILE*>(ud)) == sz ? 0 : 1;
}

// ---- Argument helpers (CrossPoint's: rounded numbers, colours as booleans or 0/1) ----

int Int(lua_State* L, int i) { return static_cast<int>(std::lround(luaL_checknumber(L, i))); }
int OptInt(lua_State* L, int i, int def) { return static_cast<int>(std::lround(luaL_optnumber(L, i, def))); }
bool ColorArg(lua_State* L, int i) { return lua_isboolean(L, i) ? lua_toboolean(L, i) : lua_tointeger(L, i) != 0; }
uint8_t Gray(bool black) { return black ? 0 : 15; }

// The "thickness, colour" or "colour, thickness" pair after a shape's fixed arguments.
void ThickColor(lua_State* L, int at, int* thickness, bool* black) {
    if (lua_gettop(L) < at) return;
    if (lua_isboolean(L, at)) {
        *black = lua_toboolean(L, at);
        if (lua_gettop(L) > at) *thickness = Int(L, at + 1);
    } else {
        *thickness = Int(L, at);
        if (lua_gettop(L) > at) *black = ColorArg(L, at + 1);
    }
}

int StyleArg(lua_State* L, int i) {
    if (lua_isboolean(L, i)) return lua_toboolean(L, i) ? 1 : 0;
    if (lua_type(L, i) == LUA_TSTRING) {
        const char* s = lua_tostring(L, i);
        if (!std::strcmp(s, "bold")) return 1;
        if (!std::strcmp(s, "italic")) return 2;
        if (!std::strcmp(s, "bold_italic") || !std::strcmp(s, "bolditalic")) return 3;
    }
    return 0;
}

bool SafeKey(const char* k) {
    return k[0] != '\0' && !std::strchr(k, '/') && !std::strchr(k, '\\') && !std::strstr(k, "..");
}

} // namespace

void LuaRunner::Host::Log(const std::string& app, const std::string& message) {
#ifdef ESP_PLATFORM
    ESP_LOGI("lua", "[%s] %s", app.c_str(), message.c_str());
#else
    std::fprintf(stderr, "lua [%s] %s\n", app.c_str(), message.c_str());
#endif
}

// ---- The smudge.* functions ---------------------------------------------------------

struct LuaApi {
    static LuaCanvas& C(lua_State* L) { return Self(L)->canvas_; }

    static LuaCanvas::Font FontArg(lua_State* L, int i, int style) {
        if (lua_type(L, i) == LUA_TSTRING) return C(L).FontFor(lua_tostring(L, i), style);
        if (lua_isnumber(L, i)) return C(L).FontForSize(static_cast<int>(lua_tonumber(L, i)), style);
        return C(L).FontFor("ui10", style);
    }

    static int clear(lua_State* L) {
        C(L).Clear(lua_toboolean(L, 1) ? 0 : 15);
        return 0;
    }
    static int refresh(lua_State* L) {
        LuaRunner* r = Self(L);
        LuaRunner::Refresh kind = LuaRunner::kRefreshAuto;
        if (lua_isboolean(L, 1) && lua_toboolean(L, 1)) kind = LuaRunner::kRefreshClean;
        if (lua_type(L, 1) == LUA_TSTRING) {
            const char* s = lua_tostring(L, 1);
            if (!std::strcmp(s, "full")) kind = LuaRunner::kRefreshClean;
            else if (!std::strcmp(s, "fast")) kind = LuaRunner::kRefreshFast;
            else if (!std::strcmp(s, "gray")) kind = LuaRunner::kRefreshFull;
        }
        r->host_.Present(kind);
        r->canvas_.MarkPresented();
        return 0;
    }
    static int full_refresh(lua_State* L) {
        Self(L)->host_.Present(LuaRunner::kRefreshClean);
        C(L).MarkPresented();
        return 0;
    }
    static int text(lua_State* L) {
        const int x = Int(L, 1), y = Int(L, 2);
        const char* s = luaL_checkstring(L, 3);
        const LuaCanvas::Font f = FontArg(L, 4, StyleArg(L, 5));
        const char* align = luaL_optstring(L, 6, "left");
        const bool black = lua_gettop(L) >= 7 ? lua_toboolean(L, 7) : true;
        int dx = 0;
        if (!std::strcmp(align, "center")) dx = C(L).TextWidth(f, s) / 2;
        else if (!std::strcmp(align, "right")) dx = C(L).TextWidth(f, s);
        C(L).Text(f, x - dx, y, s, Gray(black));
        return 0;
    }
    static int centered_text(lua_State* L) {
        const int y = Int(L, 1);
        const char* s = luaL_checkstring(L, 2);
        const LuaCanvas::Font f = FontArg(L, 3, StyleArg(L, 4));
        const bool black = lua_gettop(L) >= 5 ? lua_toboolean(L, 5) : true;
        C(L).Text(f, (C(L).W() - C(L).TextWidth(f, s)) / 2, y, s, Gray(black));
        return 0;
    }
    static int text_width(lua_State* L) {
        const char* s = luaL_checkstring(L, 1);
        lua_pushinteger(L, C(L).TextWidth(FontArg(L, 2, StyleArg(L, 3)), s));
        return 1;
    }
    static int line_height(lua_State* L) {
        lua_pushinteger(L, FontArg(L, 1, 0).line_h);
        return 1;
    }
    static int wrapped_text(lua_State* L) {
        const char* s = luaL_checkstring(L, 1);
        const int max_w = Int(L, 2);
        const LuaCanvas::Font f = FontArg(L, 3, StyleArg(L, 4));
        const int max_lines = lua_gettop(L) >= 5 ? Int(L, 5) : 100;
        const std::vector<std::string> lines = C(L).Wrap(f, s, max_w, max_lines);
        lua_createtable(L, static_cast<int>(lines.size()), 2);
        for (size_t i = 0; i < lines.size(); ++i) {
            lua_pushlstring(L, lines[i].data(), lines[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        lua_pushvalue(L, -1); // .lines is the table itself: ipairs(res) and ipairs(res.lines) both work
        lua_setfield(L, -2, "lines");
        lua_pushinteger(L, static_cast<lua_Integer>(lines.size()) * f.line_h);
        lua_setfield(L, -2, "total_height");
        return 1;
    }
    static int pixel(lua_State* L) {
        const bool black = lua_gettop(L) >= 3 ? ColorArg(L, 3) : true;
        C(L).Pixel(Int(L, 1), Int(L, 2), Gray(black));
        return 0;
    }
    static int line(lua_State* L) {
        int t = 1;
        bool black = true;
        ThickColor(L, 5, &t, &black);
        C(L).Line(Int(L, 1), Int(L, 2), Int(L, 3), Int(L, 4), t, Gray(black));
        return 0;
    }
    static int thick_line(lua_State* L) {
        C(L).Line(Int(L, 1), Int(L, 2), Int(L, 3), Int(L, 4), OptInt(L, 5, 2), 0);
        return 0;
    }
    static int rect(lua_State* L) {
        const int x = Int(L, 1), y = Int(L, 2), w = Int(L, 3), h = Int(L, 4);
        const bool fill = lua_toboolean(L, 5);
        int t = 1;
        bool black = true;
        if (fill && lua_gettop(L) >= 6) black = ColorArg(L, 6);
        else ThickColor(L, 6, &t, &black);
        if (fill) C(L).Fill(x, y, w, h, Gray(black));
        else C(L).Frame(x, y, w, h, t, Gray(black));
        return 0;
    }
    static int rect_dither(lua_State* L) {
        // The readers' checkerboards are real grays here.
        C(L).Fill(Int(L, 1), Int(L, 2), Int(L, 3), Int(L, 4), lua_toboolean(L, 5) ? 6 : 11);
        return 0;
    }
    static int gray_rect(lua_State* L) { // inkdesk: smudge.gray_rect(x, y, w, h, level 0 black .. 15 white)
        C(L).Fill(Int(L, 1), Int(L, 2), Int(L, 3), Int(L, 4), static_cast<uint8_t>(std::clamp(OptInt(L, 5, 8), 0, 15)));
        return 0;
    }
    static int rounded_rect(lua_State* L) {
        const int x = Int(L, 1), y = Int(L, 2), w = Int(L, 3), h = Int(L, 4), r = Int(L, 5);
        const bool fill = lua_toboolean(L, 6);
        int t = 1;
        bool black = true;
        ThickColor(L, 7, &t, &black);
        C(L).RoundRect(x, y, w, h, r, fill, t, Gray(black));
        return 0;
    }
    static int circle(lua_State* L) {
        const int x = Int(L, 1), y = Int(L, 2), r = Int(L, 3);
        const bool fill = lua_toboolean(L, 4);
        int t = 1;
        bool black = true;
        ThickColor(L, 5, &t, &black);
        C(L).Circle(x, y, r, fill, t, Gray(black));
        return 0;
    }
    static int triangle(lua_State* L) {
        const int x0 = Int(L, 1), y0 = Int(L, 2), x1 = Int(L, 3), y1 = Int(L, 4), x2 = Int(L, 5), y2 = Int(L, 6);
        const bool fill = lua_toboolean(L, 7);
        int t = 1;
        bool black = true;
        ThickColor(L, 8, &t, &black);
        C(L).Triangle(x0, y0, x1, y1, x2, y2, fill, t, Gray(black));
        return 0;
    }
    static int heart(lua_State* L) {
        const int cx = Int(L, 1), cy = Int(L, 2), size = OptInt(L, 3, 165), t = OptInt(L, 4, 5);
        const bool fill = lua_isboolean(L, 5) ? lua_toboolean(L, 5) : true;
        std::vector<float> pts;
        constexpr int kN = 120;
        for (int i = 0; i < kN; ++i) {
            const float a = 2.0f * 3.14159265f * i / kN;
            const float hx = 16.0f * std::pow(std::sin(a), 3.0f);
            const float hy = -(13.0f * std::cos(a) - 5.0f * std::cos(2 * a) - 2.0f * std::cos(3 * a) - std::cos(4 * a));
            pts.push_back(cx + hx / 16.0f * size);
            pts.push_back(cy + hy / 16.0f * size);
        }
        if (fill) C(L).Polygon(pts, 12);
        for (int i = 0; i < kN; ++i) {
            const int j = (i + 1) % kN;
            C(L).Line(static_cast<int>(pts[2 * i]), static_cast<int>(pts[2 * i + 1]), static_cast<int>(pts[2 * j]),
                      static_cast<int>(pts[2 * j + 1]), t, 0);
        }
        return 0;
    }
    static int draw_sprite(lua_State* L) {
        const int x = Int(L, 1), y = Int(L, 2), w = Int(L, 3), h = Int(L, 4);
        if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return 0;
        const bool inverted = lua_toboolean(L, 6), dither = lua_toboolean(L, 7);
        const size_t need = static_cast<size_t>((w + 7) / 8) * h;
        std::string bytes;
        if (lua_type(L, 5) == LUA_TSTRING) {
            size_t len = 0;
            const char* s = lua_tolstring(L, 5, &len);
            if (len >= need) {
                bytes.assign(s, need);
            } else if (len > 0) { // a file of the app
                std::string path;
                if (!lua_apps::Inside(Self(L)->app_.dir, s, &path)) return 0;
                if (!lua_apps::ReadFile(path, &bytes, need) || bytes.size() < need) return 0;
            }
        } else if (lua_istable(L, 5)) {
            bytes.resize(need);
            for (size_t i = 0; i < need; ++i) {
                lua_rawgeti(L, 5, static_cast<lua_Integer>(i + 1));
                bytes[i] = static_cast<char>(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
        }
        if (bytes.size() < need) return 0;
        C(L).Bitmap(x, y, w, h, reinterpret_cast<const uint8_t*>(bytes.data()), dither ? 10 : (inverted ? 15 : 0));
        return 0;
    }
    static int get_bounds(lua_State* L) {
        lua_pushinteger(L, C(L).W());
        lua_pushinteger(L, C(L).H());
        return 2;
    }
    static int get_metrics(lua_State* L) {
        // CrossPoint's theme metrics on the 480 x 800 readers; on the whole panel, in proportion.
        const float k = C(L).fit() == LuaCanvas::Fit::kNative ? 1.425f : 1.0f;
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, std::lround(5 * k));
        lua_setfield(L, -2, "top_padding");
        lua_pushinteger(L, std::lround(70 * k));
        lua_setfield(L, -2, "header_height");
        lua_pushinteger(L, std::lround(40 * k));
        lua_setfield(L, -2, "button_hints_height");
        lua_pushinteger(L, std::lround(20 * k));
        lua_setfield(L, -2, "content_side_padding");
        return 1;
    }
    static int button_hints(lua_State*) { return 0; } // a touch reader: no front buttons to label (as the X4 Pro)
    static int header(lua_State* L) {
        const char* title = luaL_checkstring(L, 1);
        const char* right = luaL_optstring(L, 2, "");
        C(L).Header(title, right, Self(L)->host_.Battery());
        return 0;
    }
    static int popup(lua_State* L) {
        C(L).Popup(luaL_checkstring(L, 1));
        return 0;
    }
    static int invert_rect(lua_State* L) {
        C(L).Invert(Int(L, 1), Int(L, 2), Int(L, 3), Int(L, 4));
        return 0;
    }
    static int invert_screen(lua_State* L) {
        C(L).Invert(0, 0, C(L).W(), C(L).H());
        return 0;
    }
    static int in_rect(lua_State* L) {
        const int px = Int(L, 1), py = Int(L, 2), rx = Int(L, 3), ry = Int(L, 4), rw = Int(L, 5), rh = Int(L, 6);
        lua_pushboolean(L, px >= rx && px < rx + rw && py >= ry && py < ry + rh);
        return 1;
    }

    // ---- Files: the app's folder and its saved-data folder only ----
    // A path is relative to the app's folder; an absolute one must be inside one of the two.
    static bool Resolve(lua_State* L, const char* path, std::string* out) {
        LuaRunner* r = Self(L);
        if (lua_apps::Inside(r->app_.dir, path, out)) return true;
        return path[0] == '/' && lua_apps::Inside(r->app_.data_dir, path, out);
    }
    static int save(lua_State* L) {
        const char* key = luaL_checkstring(L, 1);
        size_t len = 0;
        const char* val = luaL_checklstring(L, 2, &len);
        if (!SafeKey(key)) return 0;
        LuaRunner* r = Self(L);
        lua_apps::WriteFile(r->app_.data_dir + "/" + key + ".dat", std::string(val, len));
        return 0;
    }
    static int load(lua_State* L) {
        const char* key = luaL_checkstring(L, 1);
        std::string val;
        if (SafeKey(key) && lua_apps::ReadFile(Self(L)->app_.data_dir + "/" + key + ".dat", &val, 1 << 20)) {
            lua_pushlstring(L, val.data(), val.size());
        } else if (lua_gettop(L) >= 2) {
            lua_pushvalue(L, 2);
        } else {
            lua_pushnil(L);
        }
        return 1;
    }
    static int read_file(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        const lua_Integer max = lua_isnoneornil(L, 2) ? 65536 : luaL_checkinteger(L, 2);
        const lua_Integer off = lua_isnoneornil(L, 3) ? 0 : luaL_checkinteger(L, 3);
        std::string full;
        FILE* f = Resolve(L, path, &full) ? std::fopen(full.c_str(), "rb") : nullptr;
        if (!f) {
            lua_pushnil(L);
            return 1;
        }
        std::fseek(f, 0, SEEK_END);
        const long size = std::ftell(f);
        if (off < 0 || off >= size || max <= 0) {
            std::fclose(f);
            lua_pushliteral(L, "");
            return 1;
        }
        std::fseek(f, static_cast<long>(off), SEEK_SET);
        // Read first, close, then hand it to Lua (a Lua memory error must not leave the file open).
        const size_t n = static_cast<size_t>(std::min<long>(size - static_cast<long>(off), static_cast<long>(std::min<lua_Integer>(max, 1 << 20))));
        std::string data(n, ' ');
        data.resize(std::fread(&data[0], 1, n, f));
        std::fclose(f);
        lua_pushlstring(L, data.data(), data.size());
        return 1;
    }
    static int write_file(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        size_t len = 0;
        const char* data = luaL_checklstring(L, 2, &len);
        const bool append = lua_toboolean(L, 3);
        std::string full;
        lua_pushboolean(L, Resolve(L, path, &full) && lua_apps::WriteFile(full, std::string(data, len), append));
        return 1;
    }
    static int delete_file(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        std::string full;
        lua_pushboolean(L, Resolve(L, path, &full) && full != Self(L)->app_.dir && std::remove(full.c_str()) == 0);
        return 1;
    }
    static int file_exists(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        std::string full;
        lua_pushboolean(L, Resolve(L, path, &full) && lua_apps::Exists(full));
        return 1;
    }
    static int list_files(lua_State* L) {
        const char* sub = luaL_optstring(L, 1, "");
        std::string dir = Self(L)->app_.dir;
        if (sub[0] != '\0' && !Resolve(L, sub, &dir)) {
            lua_newtable(L);
            return 1;
        }
        std::vector<std::string> names;
        if (DIR* d = opendir(dir.c_str())) {
            while (dirent* e = readdir(d)) {
                if (e->d_name[0] != '.') names.emplace_back(e->d_name);
            }
            closedir(d);
        }
        std::sort(names.begin(), names.end());
        lua_createtable(L, static_cast<int>(names.size()), 0);
        for (size_t i = 0; i < names.size(); ++i) {
            lua_pushstring(L, names[i].c_str());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // find_section(path, tag, [endPrefix], [maxBytes], [callback]): the lines after the
    // line starting with `tag` until one starting with `endPrefix`, as a string or one
    // line at a time to `callback` (which may return false to stop).
    static int find_section(lua_State* L) {
        const char* path = luaL_checkstring(L, 1);
        const char* tag = lua_isnoneornil(L, 2) ? "" : luaL_checkstring(L, 2);
        const char* end = "[";
        size_t max_bytes = 16384;
        int cb = 0;
        for (int i = 3; i <= std::min(lua_gettop(L), 5); ++i) {
            if (lua_isfunction(L, i)) cb = i;
            else if (i == 3 && lua_type(L, i) == LUA_TSTRING) end = lua_tostring(L, i);
            else if (i == 4 && lua_isnumber(L, i)) max_bytes = static_cast<size_t>(lua_tointeger(L, i));
        }
        std::string full;
        FILE* f = Resolve(L, path, &full) ? std::fopen(full.c_str(), "rb") : nullptr;
        if (!f) {
            if (cb) lua_pushboolean(L, false);
            else lua_pushnil(L);
            return 1;
        }
        const size_t tag_len = std::strlen(tag), end_len = std::strlen(end);
        bool in = false, first = true;
        size_t total = 0;
        luaL_Buffer b;
        if (!cb) luaL_buffinit(L, &b);
        char line[512];
        while (std::fgets(line, sizeof(line), f)) {
            size_t len = std::strlen(line);
            const bool whole = len > 0 && line[len - 1] == '\n';
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) --len;
            line[len] = '\0';
            if (!whole) { // a longer line: the rest is dropped (as the readers' 512-byte buffer)
                int c;
                while ((c = std::fgetc(f)) != EOF && c != '\n') {}
            }
            if (!in) {
                if (tag_len == 0 || std::strncmp(line, tag, tag_len) == 0) {
                    in = true;
                    if (tag_len > 0) continue;
                } else {
                    continue;
                }
            }
            if (end_len > 0 && std::strncmp(line, end, end_len) == 0) break;
            if (cb) {
                lua_pushvalue(L, cb);
                lua_pushlstring(L, line, len);
                if (lua_pcall(L, 1, 1, 0) != LUA_OK) { // the callback failed: close the file, pass the error on
                    std::fclose(f);
                    return lua_error(L);
                }
                const bool stop = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
                lua_pop(L, 1);
                if (stop) break;
            } else {
                if (!first) luaL_addchar(&b, '\n');
                first = false;
                luaL_addlstring(&b, line, len);
                total += len + 1;
                if (total >= max_bytes) break;
            }
        }
        std::fclose(f);
        if (cb) {
            lua_pushboolean(L, in);
            return 1;
        }
        luaL_pushresult(&b);
        if (!in) {
            lua_pop(L, 1);
            lua_pushnil(L);
        }
        return 1;
    }
    static int dofile(lua_State* L) {
        const char* name = luaL_checkstring(L, 1);
        LuaRunner* r = Self(L);
        std::string full;
        if (!lua_apps::Inside(r->app_.dir, name, &full) || !lua_apps::Exists(full)) {
            return luaL_error(L, "cannot open %s", name);
        }
        lua_gc(L, LUA_GCCOLLECT, 0);
        const int base = lua_gettop(L);
        if (r->LoadChunk(full) != LUA_OK) return lua_error(L);
        lua_call(L, 0, LUA_MULTRET);
        return lua_gettop(L) - base;
    }
    // load() of text only: an app cannot load bytecode of its own.
    static int load_text(lua_State* L) {
        const int n = lua_gettop(L);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushvalue(L, 1);
        if (n >= 2) lua_pushvalue(L, 2);
        else lua_pushnil(L);
        lua_pushliteral(L, "t");
        if (n >= 4) lua_pushvalue(L, 4);
        else lua_pushnil(L);
        lua_call(L, 4, LUA_MULTRET);
        return lua_gettop(L) - n;
    }
    static int print(lua_State* L) {
        std::string line;
        const int n = lua_gettop(L);
        for (int i = 1; i <= n; ++i) {
            size_t len = 0;
            const char* s = luaL_tolstring(L, i, &len);
            if (i > 1) line += '\t';
            line.append(s, len);
            lua_pop(L, 1);
        }
        LuaRunner* r = Self(L);
        r->host_.Log(r->app_.id, line);
        return 0;
    }

    // ---- The rest ----
    static int exit(lua_State* L) {
        Self(L)->exit_ = true;
        return 0;
    }
    static int has_guide(lua_State* L) {
        lua_pushboolean(L, !Self(L)->app_.guide.empty());
        return 1;
    }
    static int open_guide(lua_State* L) {
        LuaRunner* r = Self(L);
        const bool has = !r->app_.guide.empty();
        if (has) r->guide_ = true;
        lua_pushboolean(L, has);
        return 1;
    }
    static int log(lua_State* L) {
        LuaRunner* r = Self(L);
        r->host_.Log(r->app_.id, luaL_checkstring(L, 1));
        return 0;
    }
    static long LocalOffset(time_t now) {
        struct tm g = {};
        gmtime_r(&now, &g);
        struct tm l = {};
        localtime_r(&now, &l);
        g.tm_isdst = l.tm_isdst;
        return static_cast<long>(now - mktime(&g));
    }
    static int time_(lua_State* L) {
        const time_t now = std::time(nullptr);
        // As the readers: local time as if it were UTC (apps format it with os.date("!...")).
        lua_pushinteger(L, now > 1700000000 ? static_cast<lua_Integer>(now + LocalOffset(now)) : 1790942400);
        return 1;
    }
    static int get_date(lua_State* L) {
        const time_t now = std::time(nullptr);
        struct tm t = {};
        if (now > 1700000000) {
            localtime_r(&now, &t);
        } else {
            t.tm_year = 126;
            t.tm_mon = 9;
            t.tm_mday = 2;
            t.tm_hour = 12;
            t.tm_wday = 5;
        }
        lua_createtable(L, 0, 8);
        lua_pushinteger(L, t.tm_year + 1900);
        lua_setfield(L, -2, "year");
        lua_pushinteger(L, t.tm_mon + 1);
        lua_setfield(L, -2, "month");
        lua_pushinteger(L, t.tm_mday);
        lua_setfield(L, -2, "day");
        lua_pushinteger(L, t.tm_hour);
        lua_setfield(L, -2, "hour");
        lua_pushinteger(L, t.tm_min);
        lua_setfield(L, -2, "min");
        lua_pushinteger(L, t.tm_sec);
        lua_setfield(L, -2, "sec");
        lua_pushinteger(L, t.tm_wday + 1);
        lua_setfield(L, -2, "wday");
        lua_pushinteger(L, now > 1700000000 ? LocalOffset(now) / 60 : 420);
        lua_setfield(L, -2, "offset_minutes");
        return 1;
    }
    static int random(lua_State* L) {
        const int n = lua_gettop(L);
        if (n == 0) {
            lua_pushnumber(L, static_cast<lua_Number>(std::rand()) / (static_cast<lua_Number>(RAND_MAX) + 1));
        } else if (n == 1) {
            const lua_Integer m = std::max<lua_Integer>(1, luaL_checkinteger(L, 1));
            lua_pushinteger(L, std::rand() % m + 1);
        } else {
            lua_Integer lo = luaL_checkinteger(L, 1), hi = luaL_checkinteger(L, 2);
            if (hi < lo) std::swap(lo, hi);
            lua_pushinteger(L, lo + std::rand() % (hi - lo + 1));
        }
        return 1;
    }
    static int millis(lua_State* L) {
        lua_pushinteger(L, static_cast<lua_Integer>(Self(L)->host_.Millis() & 0x7FFFFFFF));
        return 1;
    }
    static int request_update(lua_State* L) {
        Self(L)->redraw_ = true;
        return 0;
    }
    static int is_button_down(lua_State* L) {
        lua_pushboolean(L, false); // keys act on press here; none is reported as held
        return 1;
    }
    static int has_touch(lua_State* L) {
        lua_pushboolean(L, true);
        return 1;
    }
    static int get_battery(lua_State* L) {
        lua_pushinteger(L, Self(L)->host_.Battery());
        return 1;
    }
    static int get_device(lua_State* L) {
        lua_pushliteral(L, "x4pro"); // a touch reader with PSRAM: apps made for the X4 Pro run here
        return 1;
    }
    static int get_firmware(lua_State* L) {
        lua_pushliteral(L, "inkdesk");
        return 1;
    }
    static int get_memory(lua_State* L) {
        LuaRunner* r = Self(L);
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, static_cast<lua_Integer>(r->used_ / 1024));
        lua_setfield(L, -2, "lua_kb");
        lua_pushinteger(L, static_cast<lua_Integer>(LuaRunner::kHeapLimit / 1024));
        lua_setfield(L, -2, "lua_max_kb");
#ifdef ESP_PLATFORM
        lua_pushinteger(L, static_cast<lua_Integer>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
        lua_setfield(L, -2, "free_heap");
        lua_pushinteger(L, static_cast<lua_Integer>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        lua_setfield(L, -2, "max_alloc");
#else
        lua_pushinteger(L, 200 * 1024);
        lua_setfield(L, -2, "free_heap");
        lua_pushinteger(L, 100 * 1024);
        lua_setfield(L, -2, "max_alloc");
#endif
        return 1;
    }
    static int prevent_sleep(lua_State* L) {
        Self(L)->prevent_sleep_ = lua_gettop(L) < 1 || lua_toboolean(L, 1);
        return 0;
    }
    static int set_orientation(lua_State* L) {
        const char* name = luaL_checkstring(L, 1);
        int q = 0;
        if (!std::strcmp(name, "landscape") || !std::strcmp(name, "landscape_cw")) q = 1;
        else if (!std::strcmp(name, "landscape_ccw")) q = 3;
        else if (!std::strcmp(name, "portrait_inverted")) q = 2;
        LuaRunner* r = Self(L);
        if (r->canvas_.quarter() == q) return 0; // called from on_draw every frame: only a change counts
        r->canvas_.Begin(r->canvas_.fit(), q);
        r->turned_ = true;
        r->redraw_ = true;
        return 0;
    }

    // ---- Two-device play (peer_link.h; apps/README.md "Two-device play") ----
    static peer_link::PeerLink* Link(lua_State* L) { return Self(L)->link_; }
    static int has_link(lua_State* L) {
        lua_pushboolean(L, Link(L) != nullptr);
        return 1;
    }
    static int link_pair(lua_State* L) {
        LuaRunner* r = Self(L);
        if (r->link_) r->pair_ = true;
        lua_pushboolean(L, r->link_ != nullptr);
        return 1;
    }
    static int link_host(lua_State* L) {
        LuaRunner* r = Self(L);
        if (!r->link_) {
            lua_pushnil(L);
            return 1;
        }
        r->inbox_.clear();
        const std::string code = r->link_->Host(r->channel_, r->host_.Millis());
        lua_pushstring(L, code.c_str());
        return 1;
    }
    static int link_join(lua_State* L) {
        LuaRunner* r = Self(L);
        const char* code = luaL_checkstring(L, 1);
        r->inbox_.clear();
        lua_pushboolean(L, r->link_ && r->link_->Join(r->channel_, code, r->host_.Millis()));
        return 1;
    }
    static int link_state(lua_State* L) {
        lua_pushstring(L, Link(L) ? Link(L)->StateName() : "off");
        return 1;
    }
    static int link_role(lua_State* L) {
        peer_link::PeerLink* k = Link(L);
        if (!k || k->role() == peer_link::PeerLink::Role::kNone) lua_pushnil(L);
        else lua_pushstring(L, k->role() == peer_link::PeerLink::Role::kHost ? "host" : "guest");
        return 1;
    }
    static int link_code(lua_State* L) {
        peer_link::PeerLink* k = Link(L);
        if (!k || k->code().empty()) lua_pushnil(L);
        else lua_pushstring(L, k->code().c_str());
        return 1;
    }
    static int link_send(lua_State* L) {
        size_t len = 0;
        const char* s = luaL_checklstring(L, 1, &len);
        lua_pushboolean(L, Link(L) && Link(L)->Send(std::string(s, len)));
        return 1;
    }
    static int link_receive(lua_State* L) {
        LuaRunner* r = Self(L);
        if (r->inbox_.empty()) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushlstring(L, r->inbox_.front().data(), r->inbox_.front().size());
        r->inbox_.pop_front();
        return 1;
    }
    static int link_close(lua_State* L) {
        if (Link(L)) Link(L)->Close();
        Self(L)->inbox_.clear();
        return 0;
    }
    static int link_max(lua_State* L) {
        lua_pushinteger(L, static_cast<lua_Integer>(peer_link::kMaxMessage));
        return 1;
    }
};

// ---- The runner ---------------------------------------------------------------------------

LuaRunner::LuaRunner(const lua_apps::App& app, LuaCanvas& canvas, Host& host, peer_link::PeerLink* link)
    : app_(app), canvas_(canvas), host_(host), link_(link), channel_(peer_link::ChannelOf(app.id)) {}

LuaRunner::~LuaRunner() {
    if (L_) lua_close(L_);
}

void* LuaRunner::Alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* self = static_cast<LuaRunner*>(ud);
    if (ptr == nullptr) osize = 0; // osize is a type tag then
    if (nsize == 0) {
        if (ptr) {
            self->used_ -= std::min(self->used_, osize);
#ifdef ESP_PLATFORM
            heap_caps_free(ptr);
#else
            std::free(ptr);
#endif
        }
        return nullptr;
    }
    if (nsize > osize && self->used_ + (nsize - osize) > kHeapLimit) {
        ++self->refused_;
        return nullptr; // Lua collects and tries again, else "not enough memory"
    }
#ifdef ESP_PLATFORM
    // In PSRAM: an app must never take the internal RAM Wi-Fi, the card and the panel need.
    void* p = heap_caps_realloc(ptr, nsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void* p = std::realloc(ptr, nsize);
#endif
    if (!p) {
        ++self->refused_;
        return nullptr;
    }
    self->used_ = self->used_ - std::min(self->used_, osize) + nsize;
    self->peak_ = std::max(self->peak_, self->used_);
    return p;
}

void LuaRunner::Hook(lua_State* L, lua_Debug*) {
    LuaRunner* r = Self(L);
    const uint32_t now = r->host_.Millis();
    if (r->killed_ || now - r->call_start_ > r->limit_ms_) {
        r->killed_ = true;
        lua_sethook(L, &LuaRunner::Hook, LUA_MASKCOUNT, 1); // from now on every instruction fails
        luaL_error(L, "the app ran for more than %d s without stopping", static_cast<int>(r->limit_ms_ / 1000));
    }
    if (now - r->last_yield_ >= 100) { // a long think: the rest of the firmware gets a moment
        r->last_yield_ = now;
        r->host_.Yield();
    }
}

void LuaRunner::Fail(const std::string& message) {
    if (!error_.empty()) return;
    // "/sd/.inkdesk/apps/caro/main.lua:12: ..." reads as "main.lua:12: ...".
    std::string m = message;
    const std::string prefix = app_.dir + "/";
    for (size_t at; (at = m.find(prefix)) != std::string::npos;) m.erase(at, prefix.size());
    error_ = m.empty() ? "unknown error" : m;
    host_.Log(app_.id, "error: " + error_);
}

std::string LuaRunner::Relative(const std::string& path) const {
    if (path.compare(0, app_.dir.size() + 1, app_.dir + "/") == 0) return path.substr(app_.dir.size() + 1);
    return path;
}

std::string LuaRunner::CachePath(const std::string& path) const {
    std::string name = Relative(path);
    for (char& c : name) {
        if (c == '/') c = '_';
    }
    return app_.cache_dir + "/" + name + "c";
}

// Pushes the compiled chunk of `path`: from the cache when it is current,
// else compiled and cached. Bytecode is only read from the cache the firmware
// writes; the app's own files are always loaded as text.
int LuaRunner::LoadChunk(const std::string& path) {
    const std::string chunkname = "@" + Relative(path);
    bool hashed = false;
    const uint32_t hash = HashFile(path, &hashed);
    if (!hashed) {
        lua_pushfstring(L_, "cannot open %s", Relative(path).c_str());
        return LUA_ERRFILE;
    }
    const std::string cache = CachePath(path);
    if (FILE* f = std::fopen(cache.c_str(), "rb")) {
        if (CacheCurrent(f, hash)) {
            FileReader r{f, {}};
            const int st = lua_load(L_, ReadPiece, &r, chunkname.c_str(), "b");
            std::fclose(f);
            if (st == LUA_OK) return LUA_OK;
            lua_pop(L_, 1); // from another build of Lua: compile again
        } else {
            std::fclose(f);
        }
    }
    FILE* src = std::fopen(path.c_str(), "rb");
    if (!src) {
        lua_pushfstring(L_, "cannot open %s", Relative(path).c_str());
        return LUA_ERRFILE;
    }
    FileReader r{src, {}};
    const int st = lua_load(L_, ReadPiece, &r, chunkname.c_str(), "t");
    std::fclose(src);
    if (st != LUA_OK) return st;
    // Into the cache, written piece by piece; a torn file is removed.
    lua_apps::MakeDirs(app_.cache_dir);
    if (FILE* out = std::fopen(cache.c_str(), "wb")) {
        unsigned char h[8];
        std::memcpy(h, kCacheTag, 4);
        for (int i = 0; i < 4; ++i) h[4 + i] = static_cast<unsigned char>(hash >> (8 * i));
        const bool ok = std::fwrite(h, 1, 8, out) == 8 && lua_dump(L_, DumpPiece, out, 0) == 0;
        if (std::fclose(out) != 0 || !ok) std::remove(cache.c_str());
    }
    return LUA_OK;
}

// Every .lua file whose cache is missing or old is compiled while the heap is still
// nearly empty (compiling briefly needs two or three times what the code keeps).
void LuaRunner::Precompile() {
    std::vector<std::string> dirs{app_.dir}, scripts;
    for (size_t i = 0; i < dirs.size() && i < 16; ++i) {
        DIR* d = opendir(dirs[i].c_str());
        if (!d) continue;
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            const std::string p = dirs[i] + "/" + e->d_name;
            const size_t len = std::strlen(e->d_name);
            if (lua_apps::IsDir(p)) dirs.push_back(p);
            else if (len > 4 && std::strcmp(e->d_name + len - 4, ".lua") == 0) scripts.push_back(p);
        }
        closedir(d);
    }
    int compiled = 0;
    for (const std::string& p : scripts) {
        bool ok = false;
        const uint32_t hash = HashFile(p, &ok);
        if (!ok) continue;
        if (FILE* f = std::fopen(CachePath(p).c_str(), "rb")) {
            const bool current = CacheCurrent(f, hash);
            std::fclose(f);
            if (current) continue;
        }
        if (LoadChunk(p) == LUA_OK) ++compiled; // a broken one says so when it is loaded
        lua_pop(L_, 1);
        lua_gc(L_, LUA_GCCOLLECT, 0);
    }
    if (compiled > 0) host_.Log(app_.id, "compiled " + std::to_string(compiled) + " script(s) into the cache");
}

void LuaRunner::OpenLibraries() {
    static const luaL_Reg kLibs[] = {
        {LUA_GNAME, luaopen_base},         {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
        {LUA_MATHLIBNAME, luaopen_math},   {LUA_OSLIBNAME, luaopen_os},     {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_COLIBNAME, luaopen_coroutine}, {nullptr, nullptr},
    };
    for (const luaL_Reg* lib = kLibs; lib->func; ++lib) {
        luaL_requiref(L_, lib->name, lib->func, 1);
        lua_pop(L_, 1);
    }
    // The sandbox: no files but through smudge.*, no bytecode, nothing of the system.
    lua_pushnil(L_);
    lua_setglobal(L_, "loadfile");
    lua_getglobal(L_, "load");
    lua_pushcclosure(L_, LuaApi::load_text, 1);
    lua_setglobal(L_, "load");
    lua_register(L_, "dofile", LuaApi::dofile);
    lua_register(L_, "print", LuaApi::print);
    lua_getglobal(L_, LUA_STRLIBNAME);
    lua_pushnil(L_);
    lua_setfield(L_, -2, "dump");
    lua_pop(L_, 1);
    lua_getglobal(L_, LUA_OSLIBNAME);
    for (const char* name : {"execute", "exit", "getenv", "remove", "rename", "tmpname", "setlocale"}) {
        lua_pushnil(L_);
        lua_setfield(L_, -2, name);
    }
    lua_pop(L_, 1);

    static const luaL_Reg kSmudge[] = {
        {"clear", LuaApi::clear},
        {"refresh", LuaApi::refresh},
        {"full_refresh", LuaApi::full_refresh},
        {"text", LuaApi::text},
        {"centered_text", LuaApi::centered_text},
        {"text_width", LuaApi::text_width},
        {"wrapped_text", LuaApi::wrapped_text},
        {"line_height", LuaApi::line_height},
        {"pixel", LuaApi::pixel},
        {"line", LuaApi::line},
        {"thick_line", LuaApi::thick_line},
        {"rect", LuaApi::rect},
        {"rect_dither", LuaApi::rect_dither},
        {"gray_rect", LuaApi::gray_rect},
        {"rounded_rect", LuaApi::rounded_rect},
        {"circle", LuaApi::circle},
        {"triangle", LuaApi::triangle},
        {"heart", LuaApi::heart},
        {"draw_sprite", LuaApi::draw_sprite},
        {"sprite", LuaApi::draw_sprite},
        {"bitmap", LuaApi::draw_sprite},
        {"get_bounds", LuaApi::get_bounds},
        {"get_metrics", LuaApi::get_metrics},
        {"button_hints", LuaApi::button_hints},
        {"header", LuaApi::header},
        {"popup", LuaApi::popup},
        {"draw_popup", LuaApi::popup},
        {"invert_rect", LuaApi::invert_rect},
        {"invert_screen", LuaApi::invert_screen},
        {"invert", LuaApi::invert_screen},
        {"in_rect", LuaApi::in_rect},
        {"point_in_rect", LuaApi::in_rect},
        {"save", LuaApi::save},
        {"load", LuaApi::load},
        {"read_file", LuaApi::read_file},
        {"write_file", LuaApi::write_file},
        {"delete_file", LuaApi::delete_file},
        {"file_exists", LuaApi::file_exists},
        {"list_files", LuaApi::list_files},
        {"find_section", LuaApi::find_section},
        {"find_file_section", LuaApi::find_section},
        {"read_lines", LuaApi::find_section},
        {"dofile", LuaApi::dofile},
        {"exit", LuaApi::exit},
        {"has_guide", LuaApi::has_guide},
        {"open_guide", LuaApi::open_guide},
        {"log", LuaApi::log},
        {"time", LuaApi::time_},
        {"get_date", LuaApi::get_date},
        {"date", LuaApi::get_date},
        {"random", LuaApi::random},
        {"millis", LuaApi::millis},
        {"get_time_ms", LuaApi::millis},
        {"request_update", LuaApi::request_update},
        {"redraw", LuaApi::request_update},
        {"is_button_down", LuaApi::is_button_down},
        {"has_touch", LuaApi::has_touch},
        {"has_touchscreen", LuaApi::has_touch},
        {"get_battery", LuaApi::get_battery},
        {"battery", LuaApi::get_battery},
        {"get_device", LuaApi::get_device},
        {"get_firmware", LuaApi::get_firmware},
        {"get_memory", LuaApi::get_memory},
        {"memory", LuaApi::get_memory},
        {"prevent_sleep", LuaApi::prevent_sleep},
        {"set_orientation", LuaApi::set_orientation},
        {"has_link", LuaApi::has_link},
        {"link_pair", LuaApi::link_pair},
        {"link_host", LuaApi::link_host},
        {"link_join", LuaApi::link_join},
        {"link_state", LuaApi::link_state},
        {"link_role", LuaApi::link_role},
        {"link_code", LuaApi::link_code},
        {"link_send", LuaApi::link_send},
        {"link_receive", LuaApi::link_receive},
        {"link_close", LuaApi::link_close},
        {"link_max", LuaApi::link_max},
        {nullptr, nullptr},
    };
    luaL_newlib(L_, kSmudge);
    lua_pushvalue(L_, -1);
    lua_setglobal(L_, "smudge");
    lua_setglobal(L_, "ink"); // the old name
}

bool LuaRunner::Start() {
    L_ = lua_newstate(&LuaRunner::Alloc, this);
    if (!L_) {
        Fail("not enough memory to start Lua");
        return false;
    }
    *static_cast<LuaRunner**>(lua_getextraspace(L_)) = this;
    lua_gc(L_, LUA_GCINC, 105, 250, 0); // collect early and often, as on the readers
    OpenLibraries();
    lua_apps::MakeDirs(app_.data_dir);
    call_start_ = last_yield_ = host_.Millis();
    killed_ = false;
    lua_sethook(L_, &LuaRunner::Hook, LUA_MASKCOUNT, 1000);
    Precompile();
    call_start_ = last_yield_ = host_.Millis(); // the time limit is for running, not compiling
    if (LoadChunk(app_.dir + "/" + app_.entry) != LUA_OK) {
        Fail(lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "cannot load the app");
        lua_pop(L_, 1);
        return false;
    }
    if (lua_pcall(L_, 0, 0, 0) != LUA_OK) {
        Fail(lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "error");
        lua_pop(L_, 1);
        return false;
    }
    lua_gc(L_, LUA_GCCOLLECT, 0);
    has_update_ = PushGlobal("on_update");
    if (has_update_) lua_pop(L_, 1);
    has_on_link_ = PushGlobal("on_link");
    if (has_on_link_) lua_pop(L_, 1);
    if (PushGlobal("on_init")) Call("on_init", 0);
    redraw_ = true;
    return !HasError();
}

bool LuaRunner::PushGlobal(const char* name) {
    lua_getglobal(L_, name);
    if (lua_isfunction(L_, -1)) return true;
    lua_pop(L_, 1);
    return false;
}

void LuaRunner::Call(const char* name, int nargs) {
    // The function was pushed under its arguments by the caller (PushGlobal first).
    call_start_ = last_yield_ = host_.Millis();
    killed_ = false;
    if (lua_pcall(L_, nargs, 0, 0) != LUA_OK) {
        const char* m = lua_tostring(L_, -1);
        Fail(std::string(name) + ": " + (m ? m : "error"));
        lua_pop(L_, 1);
    }
    if (killed_) lua_sethook(L_, &LuaRunner::Hook, LUA_MASKCOUNT, 1000);
    killed_ = false;
}

#define LUA_CALLBACK(name, nargs, push)  \
    do {                                 \
        if (!L_ || HasError()) return;   \
        if (!PushGlobal(name)) return;   \
        push;                            \
        Call(name, nargs);               \
        lua_gc(L_, LUA_GCSTEP, 0);       \
    } while (0)

// An input callback the app handles: as on the readers (LuaAppActivity), the
// screen is drawn again afterwards whether or not the app asked with
// smudge.request_update() (2048, Sudoku and most CrossSmudge apps never do).
#define LUA_INPUT(name, nargs, push)     \
    do {                                 \
        if (!L_ || HasError()) return;   \
        if (!PushGlobal(name)) return;   \
        push;                            \
        Call(name, nargs);               \
        redraw_ = true;                  \
        lua_gc(L_, LUA_GCSTEP, 0);       \
    } while (0)

void LuaRunner::Draw() { LUA_CALLBACK("on_draw", 0, (void)0); }

void LuaRunner::Button(const char* name) {
    LUA_INPUT("on_button", 2, (lua_pushstring(L_, name), lua_pushboolean(L_, 1)));
}

void LuaRunner::Tap(int x, int y) {
    if (!L_ || HasError()) return;
    if (PushGlobal("on_tap")) {
        lua_pushinteger(L_, x);
        lua_pushinteger(L_, y);
        Call("on_tap", 2);
        redraw_ = true;
    }
    LUA_INPUT("on_touch", 3, (lua_pushinteger(L_, x), lua_pushinteger(L_, y), lua_pushliteral(L_, "tap")));
}

void LuaRunner::LongPress(int x, int y) {
    LUA_INPUT("on_touch", 3, (lua_pushinteger(L_, x), lua_pushinteger(L_, y), lua_pushliteral(L_, "long_press")));
}

void LuaRunner::Swipe(const char* dir) { LUA_INPUT("on_swipe", 1, lua_pushstring(L_, dir)); }

void LuaRunner::Update() {
    if (!has_update_) return;
    LUA_CALLBACK("on_update", 0, (void)0);
}

void LuaRunner::LinkEvent(const char* event, const std::string& data) {
    if (!L_ || HasError()) return;
    if (!has_on_link_) {
        if (!std::strcmp(event, "message") && inbox_.size() < 64) inbox_.push_back(data);
        return;
    }
    LUA_CALLBACK("on_link", 2, (lua_pushstring(L_, event), lua_pushlstring(L_, data.data(), data.size())));
}

#undef LUA_INPUT

void LuaRunner::Exit() {
    if (L_ && !HasError() && PushGlobal("on_exit")) Call("on_exit", 0);
    const bool failed = HasError();
    if (L_) {
        lua_close(L_);
        L_ = nullptr;
    }
    if (link_) link_->Close();
    // One line a session, as the readers' apps-memory.txt.
    char line[160];
    std::snprintf(line, sizeof(line), "%s,%u,%u,%u,%s\n", app_.id.c_str(), static_cast<unsigned>(kHeapLimit),
                  static_cast<unsigned>(peak_), static_cast<unsigned>(refused_), failed ? "error" : "ok");
    const std::string log = lua_apps::MemoryLog();
    struct stat st;
    const bool fresh = stat(log.c_str(), &st) != 0;
    if (fresh || st.st_size < 64 * 1024) {
        lua_apps::WriteFile(log, (fresh ? std::string("# app,lua_limit,lua_peak,refused,result\n") : std::string()) + line,
                            true);
    }
}
