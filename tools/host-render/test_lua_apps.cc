// Host test of the Lua apps (main/lua_runner, lua_canvas, lua_apps) and of
// two-device play (main/peer_link): run by test_lua_apps.sh from WSL.
//
//  1. The link protocol between two simulated peers: pairing by code, messages
//     both ways, in order and once under loss and duplicates, a wrong code, an
//     app on another channel, a lost peer, a peer that leaves.
//  2. The sandbox: files outside the app refused, no os.execute / loadfile /
//     bytecode, an endless loop and a memory hog stopped with a message.
//  3. Two apps paired through smudge.link_* (two LuaRunners, one loopback air).
//  4. Caro played to the end by two "readers" over the link.
//  5. Every app of apps/: started, drawn, tapped, keyed and ticked; any script
//     error is reported (the firmware must only show it).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "app_store.h"
#include "lua_apps.h"
#include "lua_canvas.h"
#include "lua_runner.h"
#include "metalio_bsp.h"
#include "peer_link.h"

// ---- A panel in memory --------------------------------------------------------------------

static uint8_t g_fb[1216][684];
static int g_rot = 0;
static int g_refreshes = 0;
extern "C" int metalio_panel_width(void) { return g_rot % 2 ? 1216 : 684; }
extern "C" int metalio_panel_height(void) { return g_rot % 2 ? 684 : 1216; }
extern "C" void metalio_panel_set_rotation(int q) { g_rot = q >= 1 && q <= 3 ? q : 0; }
extern "C" int metalio_panel_rotation(void) { return g_rot; }
static bool Map(int& x, int& y) {
    if (x < 0 || y < 0 || x >= metalio_panel_width() || y >= metalio_panel_height()) return false;
    if (g_rot == 1) {
        const int cx = x;
        x = 683 - y;
        y = cx;
    } else if (g_rot == 3) {
        const int cx = x;
        x = y;
        y = 1215 - cx;
    } else if (g_rot == 2) {
        x = 683 - x;
        y = 1215 - y;
    }
    return true;
}
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
    if (Map(x, y)) g_fb[y][x] = gray;
}
extern "C" uint8_t metalio_panel_get_pixel(int x, int y) { return Map(x, y) ? g_fb[y][x] : 15; }
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) metalio_panel_pixel(i, j, gray);
}
extern "C" void metalio_panel_clear(void) { std::memset(g_fb, 15, sizeof(g_fb)); }
extern "C" int metalio_panel_refresh(metalio_refresh_t) { return ++g_refreshes, 0; }
extern "C" int metalio_panel_refresh_area(metalio_refresh_t, int, int, int, int) { return ++g_refreshes, 0; }

// ---- Checks -----------------------------------------------------------------------------------

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(cond)) {                                                      \
            ++g_failures;                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            std::fprintf(stderr, __VA_ARGS__);                              \
            std::fprintf(stderr, "\n");                                     \
        }                                                                   \
    } while (0)

static uint32_t RealMs() {
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

// A clock the link tests move by hand; the runners' time limit uses it too.
static uint32_t g_now = 1000;
static bool g_real_clock = false;

struct TestHost : LuaRunner::Host {
    uint32_t Millis() override { return g_real_clock ? RealMs() : g_now; }
    void Present(LuaRunner::Refresh) override { ++g_refreshes; }
    void Log(const std::string& app, const std::string& m) override {
        if (std::getenv("VERBOSE")) std::fprintf(stderr, "  [%s] %s\n", app.c_str(), m.c_str());
    }
};

static uint32_t Rand32() { return static_cast<uint32_t>(std::rand()) * 2654435761u ^ static_cast<uint32_t>(std::rand()); }

// ---- 1. The protocol ----------------------------------------------------------------------------

struct Pair {
    peer_link::LoopbackAir air;
    peer_link::LoopbackAir::Endpoint* ea = air.Add();
    peer_link::LoopbackAir::Endpoint* eb = air.Add();
    peer_link::PeerLink a{ea, Rand32}, b{eb, Rand32};
    std::vector<std::string> got_a, got_b;
    std::vector<peer_link::PeerLink::Event::Kind> ev_a, ev_b;
    explicit Pair(uint32_t seed) : air(seed) {}
    void Step(uint32_t ms = 10) {
        g_now += ms;
        air.Deliver(g_now);
        a.Poll(g_now);
        b.Poll(g_now);
        peer_link::PeerLink::Event e;
        while (a.TakeEvent(&e)) {
            ev_a.push_back(e.kind);
            if (e.kind == peer_link::PeerLink::Event::Kind::kMessage) got_a.push_back(e.data);
        }
        while (b.TakeEvent(&e)) {
            ev_b.push_back(e.kind);
            if (e.kind == peer_link::PeerLink::Event::Kind::kMessage) got_b.push_back(e.data);
        }
    }
    bool RunUntil(const std::function<bool()>& done, int max_steps = 3000) {
        for (int i = 0; i < max_steps; ++i) {
            if (done()) return true;
            Step();
        }
        return done();
    }
};

static void TestProtocol() {
    const uint32_t ch = peer_link::ChannelOf("caro");
    for (int lossy = 0; lossy <= 1; ++lossy) {
        Pair p(7 + lossy);
        if (lossy) {
            p.air.loss_percent = 30;
            p.air.duplicate_percent = 20;
            p.air.delay_ms = 30;
        }
        const std::string code = p.a.Host(ch, g_now);
        CHECK(code.size() == 4, "code %s", code.c_str());
        CHECK(p.b.Join(ch, code, g_now), "join");
        CHECK(p.RunUntil([&] { return p.a.state() == peer_link::PeerLink::State::kPaired &&
                                     p.b.state() == peer_link::PeerLink::State::kPaired; }),
              "paired (lossy %d): %s / %s", lossy, p.a.StateName(), p.b.StateName());
        CHECK(p.a.role() == peer_link::PeerLink::Role::kHost && p.b.role() == peer_link::PeerLink::Role::kGuest, "roles");
        CHECK(p.a.RadioOn() && p.b.RadioOn(), "radio on while linked");
        // 40 messages each way, sent in bursts.
        std::vector<std::string> want_a, want_b;
        for (int i = 0; i < 40; ++i) {
            const std::string ma = "a" + std::to_string(i) + std::string(i % 7 * 20, 'x');
            const std::string mb = "b" + std::to_string(i);
            // A full queue (kMaxQueued waiting for acks) refuses: wait and send again.
            for (int tries = 0; !p.a.Send(ma) && tries < 2000; ++tries) p.Step();
            for (int tries = 0; !p.b.Send(mb) && tries < 2000; ++tries) p.Step();
            want_b.push_back(ma);
            want_a.push_back(mb);
            if (i % 5 == 4) p.Step();
        }
        CHECK(p.RunUntil([&] { return p.got_a.size() >= 40 && p.got_b.size() >= 40; }, 6000),
              "all delivered (lossy %d): %zu %zu", lossy, p.got_a.size(), p.got_b.size());
        CHECK(p.got_a == want_a, "a got b's messages once and in order (lossy %d)", lossy);
        CHECK(p.got_b == want_b, "b got a's messages once and in order (lossy %d)", lossy);
        if (lossy) CHECK(p.a.stats().resent + p.b.stats().resent > 0, "lost frames were sent again");
        CHECK(!p.a.Send(std::string(peer_link::kMaxMessage + 1, 'z')), "too long refused");
        // The guest leaves: the host hears "closed", both radios go off.
        p.b.Close();
        CHECK(p.RunUntil([&] { return p.a.state() == peer_link::PeerLink::State::kOff; }, 2000) || lossy,
              "host saw the guest leave: %s", p.a.StateName());
        if (p.a.state() != peer_link::PeerLink::State::kOff) { // a lossy Bye: then the peer is lost
            CHECK(p.RunUntil([&] { return p.a.state() == peer_link::PeerLink::State::kLost; }, 2000), "lost after bye lost");
        }
        p.Step();
        CHECK(!p.b.RadioOn(), "guest radio off after close");
        CHECK(!p.a.RadioOn(), "host radio off after the peer left");
    }
    {   // A wrong code and another app never pair; the waiting host gives up after 2 min.
        Pair p(3);
        const std::string code = p.a.Host(ch, g_now);
        const std::string wrong = code == "0000" ? "0001" : "0000";
        p.b.Join(ch, wrong, g_now);
        p.RunUntil([] { return false; }, 300);
        CHECK(p.a.state() == peer_link::PeerLink::State::kHosting && p.b.state() == peer_link::PeerLink::State::kJoining,
              "wrong code: not paired");
        p.b.Join(peer_link::ChannelOf("xiangqi"), code, g_now);
        p.RunUntil([] { return false; }, 300);
        CHECK(p.a.state() == peer_link::PeerLink::State::kHosting, "another app's channel: not paired");
        p.RunUntil([&] { return p.a.state() == peer_link::PeerLink::State::kLost; }, 13000);
        CHECK(p.a.state() == peer_link::PeerLink::State::kLost && !p.a.RadioOn(), "hosting times out, radio off");
    }
    {   // A peer that goes quiet is lost after kLostMs.
        Pair p(5);
        const std::string code = p.a.Host(ch, g_now);
        p.b.Join(ch, code, g_now);
        p.RunUntil([&] { return p.b.state() == peer_link::PeerLink::State::kPaired; });
        p.air.loss_percent = 100; // the guest goes out of reach without a word
        p.RunUntil([&] { return p.a.state() == peer_link::PeerLink::State::kLost; }, 1500);
        CHECK(p.a.state() == peer_link::PeerLink::State::kLost, "silent peer lost: %s", p.a.StateName());
        bool saw_lost = false;
        for (auto k : p.ev_a) saw_lost |= k == peer_link::PeerLink::Event::Kind::kLost;
        CHECK(saw_lost, "lost event raised");
    }
    std::fprintf(stderr, "protocol: done\n");
}

// ---- Helpers for apps ----------------------------------------------------------------------------

static std::string g_sd;

static lua_apps::App AppById(const std::string& id) {
    for (const auto& a : lua_apps::Scan()) {
        if (a.id == id) return a;
    }
    std::fprintf(stderr, "no app %s\n", id.c_str());
    std::exit(2);
}

static void WriteApp(const std::string& id, const std::string& main_lua) {
    const std::string dir = lua_apps::InstallDir() + "/" + id;
    lua_apps::WriteFile(dir + "/manifest.json", "{\"id\":\"" + id + "\",\"name\":\"" + id + "\",\"entry\":\"main.lua\"}");
    lua_apps::WriteFile(dir + "/main.lua", main_lua);
}

// ---- 2. The sandbox --------------------------------------------------------------------------------

static void TestSandbox() {
    lua_apps::WriteFile(g_sd + "/secret.txt", "do not read");
    lua_apps::WriteFile(lua_apps::InstallDir() + "/other/data.txt", "another app's");
    WriteApp("sandbox", R"(
local r = {}
local function add(k, v) r[#r + 1] = k .. "=" .. tostring(v) end
function on_init()
  add("abs", smudge.read_file("/secret.txt") == nil)
  add("dotdot", smudge.read_file("../other/data.txt") == nil)
  add("other", smudge.read_file(")" + lua_apps::InstallDir() + R"(/other/data.txt") == nil)
  add("write_out", smudge.write_file("../../evil.txt", "x") == false)
  add("write_abs", smudge.write_file(")" + g_sd + R"(/evil.txt", "x") == false)
  add("write_own", smudge.write_file("mine.txt", "hello") == true)
  add("read_own", smudge.read_file("mine.txt") == "hello")
  add("delete_out", smudge.delete_file("../other/data.txt") == false)
  add("exists_out", smudge.file_exists("/secret.txt") == false)
  add("list_out", #smudge.list_files("/") == 0)
  add("execute", os.execute == nil)
  add("remove", os.remove == nil)
  add("getenv", os.getenv == nil)
  add("loadfile", loadfile == nil)
  add("io", io == nil)
  add("debug", debug == nil)
  add("package", package == nil and require == nil)
  add("dump", string.dump == nil)
  local f = load("return 1 + 1")
  add("load_text", f and f() == 2)
  add("load_binary", load("\27Lua") == nil)
  add("dofile_out", pcall(dofile, "../other/data.txt") == false)
  smudge.save("res", table.concat(r, ","))
  smudge.save("../escape", "x")
end
function on_draw() smudge.clear() smudge.text(10, 10, "ok", "ui12") end
function on_button(b)
  if b == "up" then while true do end end
  if b == "down" then local t = {} for i = 1, 1e8 do t[i] = string.rep("x", 100) .. i end end
  if b == "left" then error("boom") end
  if b == "right" then while true do pcall(function() while true do end end) end end
end
)");
    TestHost host;
    LuaCanvas canvas;
    canvas.Begin(LuaCanvas::Fit::kScale, 0);
    {
        LuaRunner r(AppById("sandbox"), canvas, host, nullptr);
        CHECK(r.Start(), "sandbox app starts: %s", r.Error().c_str());
        std::string res;
        lua_apps::ReadFile(lua_apps::DataRoot() + "/sandbox/res.dat", &res);
        std::fprintf(stderr, "sandbox: %s\n", res.c_str());
        CHECK(!res.empty() && res.find("=false") == std::string::npos, "every sandbox check true: %s", res.c_str());
        CHECK(!lua_apps::Exists(lua_apps::DataRoot() + "/escape.dat"), "save key with a path refused");
        CHECK(!lua_apps::Exists(g_sd + "/evil.txt"), "nothing written outside");
        r.Draw();
        CHECK(!r.HasError(), "draw ok");
        g_real_clock = true;
        r.SetCallbackLimit(1500);
        const uint32_t t0 = RealMs();
        r.Button("up");
        CHECK(r.HasError() && r.Error().find("more than") != std::string::npos, "endless loop stopped: %s", r.Error().c_str());
        CHECK(RealMs() - t0 < 5000, "stopped in time");
        r.Exit();
    }
    {
        LuaRunner r(AppById("sandbox"), canvas, host, nullptr);
        r.SetCallbackLimit(1500);
        r.Start();
        r.Button("right"); // an endless loop that catches its own errors
        CHECK(r.HasError(), "pcall loop stopped: %s", r.Error().c_str());
        r.Exit();
    }
    {
        LuaRunner r(AppById("sandbox"), canvas, host, nullptr);
        r.SetCallbackLimit(60000);
        r.Start();
        r.Button("down");
        CHECK(r.HasError() && r.Error().find("memory") != std::string::npos, "memory hog stopped: %s", r.Error().c_str());
        CHECK(r.PeakBytes() <= LuaRunner::kHeapLimit, "peak %zu within the limit", r.PeakBytes());
        r.Exit();
    }
    g_real_clock = false;
    {
        LuaRunner r(AppById("sandbox"), canvas, host, nullptr);
        r.Start();
        r.Button("left");
        CHECK(r.HasError() && r.Error().find("main.lua:") != std::string::npos && r.Error().find("boom") != std::string::npos,
              "error with file and line: %s", r.Error().c_str());
        r.Exit();
    }
    WriteApp("broken", "function on_init( this is not lua");
    {
        LuaRunner r(AppById("broken"), canvas, host, nullptr);
        CHECK(!r.Start() && r.Error().find("main.lua") != std::string::npos, "syntax error reported: %s", r.Error().c_str());
        r.Exit();
    }
    // As on the readers, a handled input is drawn again without smudge.request_update()
    // (2048 and Sudoku never call it); an input the app has no callback for is not.
    WriteApp("noupdate", R"(
n = 0
function on_draw() smudge.clear() smudge.text(10, 10, tostring(n), "ui12") end
function on_tap() n = n + 1 end
function on_swipe() n = n + 1 end
)");
    {
        LuaRunner r(AppById("noupdate"), canvas, host, nullptr);
        CHECK(r.Start(), "noupdate app starts: %s", r.Error().c_str());
        r.TakeRedraw();
        r.Tap(5, 5);
        CHECK(r.TakeRedraw(), "tap redraws without request_update");
        r.Swipe("left");
        CHECK(r.TakeRedraw(), "swipe redraws without request_update");
        r.Button("up");
        CHECK(!r.TakeRedraw(), "no on_button: no redraw");
        r.Exit();
    }
    std::fprintf(stderr, "sandbox: done\n");
}

// ---- 3./4. Two apps over the link ----------------------------------------------------------------

// Two runners of one app on one air: each one's link events go to its app.
struct TwoReaders {
    peer_link::LoopbackAir air{11};
    peer_link::LoopbackAir::Endpoint* ea = air.Add();
    peer_link::LoopbackAir::Endpoint* eb = air.Add();
    peer_link::PeerLink la{ea, Rand32}, lb{eb, Rand32};
    TestHost host;
    LuaCanvas ca, cb;
    std::unique_ptr<LuaRunner> a, b;
    explicit TwoReaders(const std::string& id) {
        ca.Begin(LuaCanvas::Fit::kScale, 0);
        cb.Begin(LuaCanvas::Fit::kScale, 0);
        a = std::make_unique<LuaRunner>(AppById(id), ca, host, &la);
        b = std::make_unique<LuaRunner>(AppById(id), cb, host, &lb);
    }
    static const char* Name(peer_link::PeerLink::Event::Kind k) {
        switch (k) {
        case peer_link::PeerLink::Event::Kind::kPaired: return "paired";
        case peer_link::PeerLink::Event::Kind::kLost: return "lost";
        case peer_link::PeerLink::Event::Kind::kClosed: return "closed";
        default: return "message";
        }
    }
    void Pump(LuaRunner& r, peer_link::PeerLink& l) {
        peer_link::PeerLink::Event e;
        while (l.TakeEvent(&e)) {
            std::string data = e.data;
            r.LinkEvent(Name(e.kind), data);
            if (r.TakeRedraw()) r.Draw();
        }
        r.Update();
        if (r.TakeRedraw()) r.Draw();
    }
    void Step(uint32_t ms = 10) {
        g_now += ms;
        air.Deliver(g_now);
        la.Poll(g_now);
        lb.Poll(g_now);
        Pump(*a, la);
        Pump(*b, lb);
    }
};

static void TestLinkApps() {
    WriteApp("linktest", R"(
local role, got, n = nil, {}, 0
function on_init() end
function on_draw() smudge.clear() smudge.text(10, 10, smudge.link_state(), "ui12") end
function on_link(ev, data)
  if ev == "paired" then
    role = data
    smudge.link_send("hello from " .. data)
  elseif ev == "message" then
    got[#got + 1] = data
    smudge.save("got_" .. role, table.concat(got, "|"))
    if #got < 5 then smudge.link_send(role .. #got) end
  end
end
function on_button(b)
  if b == "up" then smudge.save("code", smudge.link_host()) end
  if b == "down" then smudge.link_join(smudge.load("code", "")) end
  if b == "confirm" then smudge.save("state_" .. tostring(smudge.link_role()), smudge.link_state()) end
end
)");
    TwoReaders t("linktest");
    CHECK(t.a->Start() && t.b->Start(), "link apps start");
    t.a->Button("up");
    t.b->Button("down");
    for (int i = 0; i < 600; ++i) t.Step();
    std::string ga, gb;
    lua_apps::ReadFile(lua_apps::DataRoot() + "/linktest/got_host.dat", &ga);
    lua_apps::ReadFile(lua_apps::DataRoot() + "/linktest/got_guest.dat", &gb);
    std::fprintf(stderr, "link apps: host got \"%s\", guest got \"%s\"\n", ga.c_str(), gb.c_str());
    CHECK(ga == "hello from guest|guest1|guest2|guest3|guest4", "host's messages: %s", ga.c_str());
    CHECK(gb == "hello from host|host1|host2|host3|host4", "guest's messages: %s", gb.c_str());
    t.a->Button("confirm");
    std::string st;
    lua_apps::ReadFile(lua_apps::DataRoot() + "/linktest/state_host.dat", &st);
    CHECK(st == "paired", "link_state paired: %s", st.c_str());
    CHECK(!t.a->HasError() && !t.b->HasError(), "no errors: %s %s", t.a->Error().c_str(), t.b->Error().c_str());
    t.a->Exit(); // leaving closes the link: the radio goes off at the next poll
    for (int i = 0; i < 20; ++i) t.Step();
    CHECK(!t.la.RadioOn(), "radio off after the app ended");
    std::fprintf(stderr, "link apps: done\n");
}

// Caro on two readers: each taps its moves; the game must end with the same board on both.
static void TestCaroTwoReaders() {
    const lua_apps::App caro = AppById("caro");
    if (!caro.link) {
        std::fprintf(stderr, "caro: no two-reader mode yet (skipped)\n");
        return;
    }
    TwoReaders t("caro");
    CHECK(t.a->Start() && t.b->Start(), "caro starts on both");
    // The test hooks of the app (caro/link.lua): pair through link_host/link_join, then play.
    t.a->Button("test_host");
    std::string code;
    lua_apps::ReadFile(lua_apps::DataRoot() + "/caro/test_code.dat", &code);
    CHECK(code.size() == 4, "caro shows a code: %s", code.c_str());
    t.b->Button("test_join");
    for (int i = 0; i < 300; ++i) t.Step();
    // Moves by turns: X (host) along row 7, O (guest) along row 8: X wins at its fifth.
    for (int m = 0; m < 9; ++m) {
        LuaRunner& who = m % 2 == 0 ? *t.a : *t.b;
        who.Button(m % 2 == 0 ? ("test_move_" + std::to_string(7 * 15 + 3 + m / 2)).c_str()
                              : ("test_move_" + std::to_string(8 * 15 + 3 + m / 2)).c_str());
        for (int i = 0; i < 60; ++i) t.Step();
    }
    std::string ra, rb;
    t.a->Button("test_state");
    t.b->Button("test_state");
    lua_apps::ReadFile(lua_apps::DataRoot() + "/caro/test_state_host.dat", &ra);
    lua_apps::ReadFile(lua_apps::DataRoot() + "/caro/test_state_guest.dat", &rb);
    std::fprintf(stderr, "caro: host %s\ncaro: guest %s\n", ra.c_str(), rb.c_str());
    CHECK(!ra.empty() && ra == rb, "both boards the same");
    CHECK(ra.find("winner=1") != std::string::npos, "X won on both: %s", ra.c_str());
    CHECK(!t.a->HasError() && !t.b->HasError(), "no errors: %s / %s", t.a->Error().c_str(), t.b->Error().c_str());
    t.a->Exit();
    t.b->Exit();
}

// Xiangqi and Tien Len on two readers: each reader makes its moves by a test hook
// (`move`: the first legal move, or what the computer would play) and both must
// end with the same game.
static void TestTwoReaderGame(const std::string& id, const std::string& move, int turns, int steps) {
    if (!AppById(id).link) return;
    TwoReaders t(id);
    CHECK(t.a->Start() && t.b->Start(), "%s starts on both", id.c_str());
    t.a->Button("test_host");
    t.b->Button("test_join");
    for (int i = 0; i < 300; ++i) t.Step();
    int hands_over = 0;
    for (int m = 0; m < turns; ++m) {
        if (id == "tienlen" && m == turns / 2) { // a second hand, whatever the first one did
            t.a->Button("test_state");
            std::string st;
            lua_apps::ReadFile(lua_apps::DataRoot() + "/tienlen/test_state_host.dat", &st);
            if (st.find("|1|") != std::string::npos) ++hands_over;
            t.a->Button("test_next");
            for (int i = 0; i < steps; ++i) t.Step();
        }
        t.a->Button(move.c_str());
        t.b->Button(move.c_str());
        for (int i = 0; i < steps; ++i) t.Step();
    }
    for (int i = 0; i < 200; ++i) t.Step(); // the last table on its way to the guest
    t.a->Button("test_state");
    t.b->Button("test_state");
    std::string ra, rb;
    lua_apps::ReadFile(lua_apps::DataRoot() + "/" + id + "/test_state_host.dat", &ra);
    lua_apps::ReadFile(lua_apps::DataRoot() + "/" + id + "/test_state_guest.dat", &rb);
    std::fprintf(stderr, "%s: host  %s\n%s: guest %s\n", id.c_str(), ra.c_str(), id.c_str(), rb.c_str());
    CHECK(ra.size() > 8 && ra == rb, "%s: the same game on both readers", id.c_str());
    if (id == "tienlen") std::fprintf(stderr, "tienlen: first hand over by midway: %d\n", hands_over);
    CHECK(!t.a->HasError() && !t.b->HasError(), "%s: no errors: %s / %s", id.c_str(), t.a->Error().c_str(),
          t.b->Error().c_str());
    t.a->Exit();
    t.b->Exit();
}

// ---- 6. The store ------------------------------------------------------------------------------------

// GitHub stands in: the repository's apps/ folder, by the part of the URL after "/apps/".
static int g_fetches = 0, g_fail_after = -1;
static std::string g_bad_manifest_for;
static bool MirrorFetch(const std::string& url, std::string* body, std::string* error) {
    ++g_fetches;
    if (g_fail_after >= 0 && g_fetches > g_fail_after) {
        *error = "connection dropped";
        return false;
    }
    const size_t at = url.find("/apps/");
    if (at == std::string::npos || !lua_apps::ReadFile(std::string(APPS_MIRROR) + url.substr(at + 5), body, 4 << 20)) {
        *error = "404";
        return false;
    }
    if (!g_bad_manifest_for.empty() && url.find("/" + g_bad_manifest_for + "/manifest.json") != std::string::npos) {
        *body = "{\"id\":\"someone_else\"}";
    }
    return true;
}

static void TestStore() {
    CHECK(app_store::CompareVersions("1.10.0", "1.9.2") > 0 && app_store::CompareVersions("1.0", "1.0.0") == 0 &&
              app_store::CompareVersions("0.9", "1.0.1") < 0, "versions compare");
    CHECK(!app_store::SafeFile("../x") && !app_store::SafeFile("/etc/x") && !app_store::SafeFile("a/../b") &&
              !app_store::SafeFile(".hidden") && app_store::SafeFile("sprites/r1.raw"), "file paths checked");
    app_store::Catalog bad;
    std::string err;
    CHECK(app_store::Parse(R"({"repo":"x/y","apps":[{"id":"ok","files":["main.lua"]},
        {"id":"evil","files":["main.lua","../../boot.bin"]},{"id":"../up","files":["main.lua"]},
        {"id":"nomain","files":["a.lua"]}]})", &bad, &err) && bad.apps.size() == 1 && bad.apps[0].id == "ok",
          "bad catalog entries left out: %zu", bad.apps.size());

    app_store::Catalog cat;
    g_fetches = 0;
    CHECK(app_store::Load(MirrorFetch, &cat, &err), "catalog loads: %s", err.c_str());
    CHECK(cat.source == "thebitsworld/inkdesk-metalio", "our catalog first: %s", cat.source.c_str());
    // Every app of the catalog: removed, installed from it, then it must start and draw.
    TestHost host;
    int installed = 0;
    for (const app_store::Entry& e : cat.apps) {
        app_store::RemoveTree(lua_apps::InstallDir() + "/" + e.id);
        std::string why;
        const bool ok = app_store::Install(e, cat.base, MirrorFetch, nullptr, &why);
        CHECK(ok, "install %s: %s", e.id.c_str(), why.c_str());
        if (!ok) continue;
        ++installed;
        LuaCanvas canvas;
        canvas.Begin(LuaCanvas::Fit::kScale, 0);
        g_real_clock = true;
        LuaRunner r(AppById(e.id), canvas, host, nullptr);
        r.SetCallbackLimit(20000);
        const bool started = r.Start();
        if (started) r.Draw();
        CHECK(started && !r.HasError(), "%s from the store runs: %s", e.id.c_str(), r.Error().c_str());
        r.Exit();
        g_real_clock = false;
    }
    std::fprintf(stderr, "store: %d of %zu apps installed from the catalog and started\n", installed, cat.apps.size());
    app_store::Mark(&cat);
    const app_store::Entry* pomo = nullptr;
    for (const auto& e : cat.apps) {
        if (e.id == "pomodoro") pomo = &e;
    }
    CHECK(pomo && pomo->installed && !pomo->Update(), "pomodoro installed, up to date");
    if (!pomo) return;
    // An update keeps what the app saved; an old version is offered the update.
    lua_apps::WriteFile(lua_apps::DataRoot() + "/pomodoro/today.dat", "kept");
    std::string manifest;
    const std::string mpath = lua_apps::InstallDir() + "/pomodoro/manifest.json";
    lua_apps::ReadFile(mpath, &manifest);
    lua_apps::WriteFile(mpath, "{\"id\":\"pomodoro\",\"name\":\"Pomodoro\",\"version\":\"0.1.0\",\"entry\":\"main.lua\"}");
    app_store::Mark(&cat);
    CHECK(pomo->Update(), "an older version installed: update offered");
    // A connection dropped half way: the installed app stays as it was.
    g_fetches = 0;
    g_fail_after = 2;
    CHECK(!app_store::Install(*pomo, cat.base, MirrorFetch, nullptr, &err), "dropped download fails");
    g_fail_after = -1;
    std::string after;
    lua_apps::ReadFile(mpath, &after);
    CHECK(after.find("0.1.0") != std::string::npos, "old app untouched after a failed update");
    CHECK(!lua_apps::Exists(lua_apps::InstallDir() + "/.pomodoro.new"), "no half-installed folder left");
    // A manifest naming another app is refused.
    g_bad_manifest_for = "pomodoro";
    CHECK(!app_store::Install(*pomo, cat.base, MirrorFetch, nullptr, &err), "manifest of another id refused");
    g_bad_manifest_for.clear();
    int steps = 0;
    CHECK(app_store::Install(*pomo, cat.base, MirrorFetch, [&](int, int, const std::string&) { ++steps; }, &err),
          "update: %s", err.c_str());
    CHECK(steps == static_cast<int>(pomo->files.size()) + 1, "progress for each file");
    std::string kept;
    lua_apps::ReadFile(lua_apps::DataRoot() + "/pomodoro/today.dat", &kept);
    CHECK(kept == "kept", "saved data kept through the update");
    app_store::Mark(&cat);
    CHECK(!pomo->Update(), "up to date after the update");
    // Removing: the folder goes, the saved data stays.
    CHECK(app_store::Remove("pomodoro", false, &err), "remove: %s", err.c_str());
    CHECK(!lua_apps::Exists(lua_apps::InstallDir() + "/pomodoro") && lua_apps::Exists(lua_apps::DataRoot() + "/pomodoro/today.dat"),
          "removed, data kept");
    CHECK(!app_store::Remove("../apps-data", false, &err), "remove refuses a path");
    CHECK(app_store::Install(*pomo, cat.base, MirrorFetch, nullptr, &err), "installed again");
    std::fprintf(stderr, "store: done\n");
}

// ---- 5. Every app ---------------------------------------------------------------------------------

static void TestAllApps(const std::string& only) {
    std::mt19937 rng(42);
    int run = 0;
    std::vector<std::string> failed;
    TestHost host;
    for (const lua_apps::App& app : lua_apps::Scan()) {
        if (app.id == "sandbox" || app.id == "broken" || app.id == "linktest" || app.id == "other") continue;
        if (!only.empty() && app.id != only) continue;
        ++run;
        g_real_clock = true;
        LuaCanvas canvas;
        canvas.Begin(app.fit, 0);
        LuaRunner r(app, canvas, host, nullptr);
        r.SetCallbackLimit(20000);
        const uint32_t t0 = RealMs();
        bool ok = r.Start();
        int events = 0;
        static const char* kButtons[] = {"up", "down", "left", "right", "confirm"};
        for (int i = 0; ok && i < 60 && !r.HasError(); ++i) {
            if (r.TakeRedraw()) {
                canvas.Clear(15);
                r.Draw();
            }
            const int k = static_cast<int>(rng() % 10);
            if (k < 6) r.Tap(static_cast<int>(rng() % canvas.W()), static_cast<int>(rng() % canvas.H()));
            else if (k < 7) r.LongPress(static_cast<int>(rng() % canvas.W()), static_cast<int>(rng() % canvas.H()));
            else if (k < 9) r.Button(kButtons[rng() % 5]);
            else r.Update();
            r.Update();
            ++events;
            if (r.TakeExit()) { // the app closed itself: start it again, as a user would
                r.Exit();
                break;
            }
            r.TakeGuide();
            r.TakePair();
            r.TakeTurned();
        }
        if (!r.HasError()) {
            canvas.Clear(15);
            r.Draw();
        }
        const std::string err = r.Error();
        const size_t peak = r.PeakBytes();
        r.Exit();
        canvas.End();
        std::fprintf(stderr, "app %-12s %-5s %3d events, Lua peak %4zu KB, %5u ms%s%s\n", app.id.c_str(),
                     err.empty() ? "ok" : "ERROR", events, peak / 1024, RealMs() - t0, err.empty() ? "" : ": ",
                     err.c_str());
        if (!err.empty()) failed.push_back(app.id);
    }
    g_real_clock = false;
    std::fprintf(stderr, "apps: %d run, %zu with script errors\n", run, failed.size());
    CHECK(run > 0, "apps found");
    for (const auto& id : {"2048", "caro", "sudoku", "solitaire", "pomodoro"}) {
        if (!only.empty() && only != id) continue;
        CHECK(std::find(failed.begin(), failed.end(), id) == failed.end(), "%s runs without errors", id);
    }
}

int main(int argc, char** argv) {
    g_sd = METALIO_SD_MOUNT;
    std::srand(1);
    metalio_panel_clear();
    const std::string only = argc > 1 ? argv[1] : "";
    if (only.empty()) {
        TestProtocol();
        TestSandbox();
        TestLinkApps();
        TestCaroTwoReaders();
        TestTwoReaderGame("xiangqi", "test_first", 12, 40);
        TestTwoReaderGame("tienlen", "test_auto", 80, 120);
        TestStore();
    }
    TestAllApps(only);
    std::fprintf(stderr, "%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
