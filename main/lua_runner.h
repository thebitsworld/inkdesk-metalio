#pragma once

// One Lua app running (the "smudge" engine of CrossSmudge, MIT, as ported to
// xteink-pokemon-game, here on inkdesk's drawing kit). Its own Lua 5.4
// state with at most 2 MB, in PSRAM; scripts compiled once into a bytecode
// cache on the card; a sandbox: the app reads and writes only its own folder
// and its saved-data folder, has no io/package/debug libraries, cannot load
// bytecode, and a callback that runs too long is stopped. Any error in a
// script ends the app with its message (HasError); the firmware goes on.
//
// The calls below run the app's callbacks (on_init, on_draw, on_tap, ...).
// What the app asks for in them (a redraw, leaving, its guide, the pairing
// screen) is kept as requests the caller takes afterwards.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

#include "lua_apps.h"
#include "lua_canvas.h"

struct lua_State;
namespace peer_link {
class PeerLink;
}

class LuaRunner {
public:
    static constexpr size_t kHeapLimit = 2 * 1024 * 1024;
    static constexpr uint32_t kCallbackLimitMs = 15000; // one callback may run this long

    enum Refresh { kRefreshAuto = 0, kRefreshFast, kRefreshFull, kRefreshClean };

    /** What the runner needs from around it. */
    class Host {
    public:
        virtual ~Host() = default;
        virtual uint32_t Millis() = 0;
        /** smudge.refresh() during a callback: put what is drawn on the panel now. */
        virtual void Present(Refresh kind) = 0;
        /** A long callback: let other tasks run a moment. */
        virtual void Yield() {}
        virtual int Battery() { return 100; }
        virtual void Log(const std::string& app, const std::string& message);
    };

    LuaRunner(const lua_apps::App& app, LuaCanvas& canvas, Host& host, peer_link::PeerLink* link);
    ~LuaRunner();

    /** Create the state, compile the app into the cache, run main.lua and on_init. False: HasError. */
    bool Start();
    void Draw();
    void Button(const char* name);
    void Tap(int x, int y);
    void LongPress(int x, int y);
    void Swipe(const char* dir);
    void Update();
    bool HasUpdate() const { return has_update_; }
    /** A link event: "paired" (data: role), "message" (data), "lost", "closed", "cancelled". */
    void LinkEvent(const char* event, const std::string& data);
    /** on_exit, then the state is closed and the memory log written. */
    void Exit();

    // Requests taken by the caller after a call.
    bool TakeRedraw() { return Take(redraw_); }
    bool TakeExit() { return Take(exit_); }
    bool TakeGuide() { return Take(guide_); }
    bool TakePair() { return Take(pair_); }
    /** smudge.set_orientation changed the screen (a clean refresh is due). */
    bool TakeTurned() { return Take(turned_); }
    Refresh refresh_hint() const { return refresh_hint_; }
    bool PreventSleep() const { return prevent_sleep_; }

    bool HasError() const { return !error_.empty(); }
    const std::string& Error() const { return error_; }
    const lua_apps::App& app() const { return app_; }

    /** For tests: a shorter limit for one callback. */
    void SetCallbackLimit(uint32_t ms) { limit_ms_ = ms; }

    size_t PeakBytes() const { return peak_; }
    size_t Bytes() const { return used_; }
    uint32_t Refused() const { return refused_; }

private:
    friend struct LuaApi;
    static bool Take(bool& flag) {
        const bool r = flag;
        flag = false;
        return r;
    }
    static void* Alloc(void* ud, void* ptr, size_t osize, size_t nsize);
    static void Hook(lua_State* L, struct lua_Debug* ar);
    void OpenLibraries();
    /** Calls global `name` with `nargs` arguments already pushed (under the function). */
    void Call(const char* name, int nargs);
    bool PushGlobal(const char* name);
    void Fail(const std::string& message);
    int LoadChunk(const std::string& path); // pushes the chunk or an error message
    void Precompile();
    std::string CachePath(const std::string& path) const;
    std::string Relative(const std::string& path) const;

    lua_apps::App app_;
    LuaCanvas& canvas_;
    Host& host_;
    peer_link::PeerLink* link_;
    lua_State* L_ = nullptr;
    std::string error_;
    bool redraw_ = false, exit_ = false, guide_ = false, pair_ = false, turned_ = false;
    bool prevent_sleep_ = false, has_update_ = false, has_on_link_ = false;
    Refresh refresh_hint_ = kRefreshAuto;
    size_t used_ = 0, peak_ = 0;
    uint32_t refused_ = 0;
    uint32_t call_start_ = 0, last_yield_ = 0;
    uint32_t limit_ms_ = kCallbackLimitMs;
    bool killed_ = false; // the callback ran too long: every instruction errors until it is out
    std::deque<std::string> inbox_; // link messages for smudge.link_receive (apps without on_link)
    uint32_t channel_ = 0;
};
