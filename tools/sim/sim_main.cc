// inkdesk simulator: the Pokémon feature and the reader on the PC.
//
// A window the size of the panel (684 x 1216, scaled by --zoom); the mouse is
// the finger. The shell is minimal - the Thêm tab, a reader on one book, the
// on-screen keyboard - but what runs inside is the device's own code:
// ExploreView, ReaderView, PokemonApp, PokemonReading, and the game with its
// saves on a directory that stands in for the SD card.
//
// With --script there is no window: steps run one after another and `shot`
// saves the screen (PGM; sim.sh turns them into PNG).

#include <SDL.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "PokemonDevice.h"
#include "apps_app.h"
#include "link_radio.h"
#include "bookmarks.h"
#include "explore_view.h"
#include "home_view.h"
#include "gesture.h"
#include "metalio_bsp.h"
#include "note_editor.h"
#include "pokemon_app.h"
#include "pokemon_reading.h"
#include "reader_view.h"
#include "sd_fonts.h"
#include "txt_book.h"
#include "ui.h"

// ---- The panel: a framebuffer shown in the window ------------------------------------

static uint8_t g_fb[1216][684]; // gray 0 black .. 15 white, portrait
static int g_rotation = 0;
static SDL_Window* g_win = nullptr;
static SDL_Renderer* g_ren = nullptr;
static SDL_Texture* g_tex = nullptr;
static bool g_eink = false; // flash on clean refreshes, like the panel
static bool g_fx_shots = false; // script `fxshots`: save the screen at every effect frame
static int g_fx_count = 0;
static void SavePgm(const std::string& path);
extern std::string g_shots;
extern std::string g_apps_mirror;
static void Present(metalio_refresh_t kind);

extern "C" int metalio_panel_width(void) { return g_rotation % 2 ? 1216 : 684; }
extern "C" int metalio_panel_height(void) { return g_rotation % 2 ? 684 : 1216; }
extern "C" void metalio_panel_set_rotation(int q) { g_rotation = q >= 1 && q <= 3 ? q : 0; }
extern "C" int metalio_panel_rotation(void) { return g_rotation; }
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
    if (x < 0 || y < 0 || x >= metalio_panel_width() || y >= metalio_panel_height()) return;
    if (g_rotation == 1) {
        const int cx = x;
        x = 683 - y;
        y = cx;
    } else if (g_rotation == 3) {
        const int cx = x;
        x = y;
        y = 1215 - cx;
    } else if (g_rotation == 2) {
        x = 683 - x;
        y = 1215 - y;
    }
    g_fb[y][x] = gray;
}
extern "C" uint8_t metalio_panel_get_pixel(int x, int y) {
    if (x < 0 || y < 0 || x >= metalio_panel_width() || y >= metalio_panel_height()) return 15;
    if (g_rotation == 1) {
        const int cx = x;
        x = 683 - y;
        y = cx;
    } else if (g_rotation == 3) {
        const int cx = x;
        x = y;
        y = 1215 - cx;
    } else if (g_rotation == 2) {
        x = 683 - x;
        y = 1215 - y;
    }
    return g_fb[y][x];
}
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) metalio_panel_pixel(i, j, gray);
}
extern "C" void metalio_panel_clear(void) {
    for (auto& row : g_fb)
        for (auto& p : row) p = 15;
}
extern "C" int metalio_panel_refresh(metalio_refresh_t kind) {
    Present(kind);
    return 0;
}
extern "C" int metalio_panel_refresh_area(metalio_refresh_t kind, int, int, int, int) {
    Present(kind);
    return 0;
}

static void SavePgm(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P5\n684 1216\n255\n");
    for (auto& row : g_fb)
        for (auto p : row) std::fputc(p * 17, f);
    std::fclose(f);
}

static void Draw(bool invert = false, bool blank = false) {
    if (!g_ren) return;
    void* pixels = nullptr;
    int pitch = 0;
    if (SDL_LockTexture(g_tex, nullptr, &pixels, &pitch) != 0) return;
    for (int y = 0; y < 1216; ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
        for (int x = 0; x < 684; ++x) {
            uint32_t v = blank ? (invert ? 0 : 255) : g_fb[y][x] * 17;
            if (invert && !blank) v = 255 - v;
            row[x] = 0xFF000000u | (v << 16) | (v << 8) | v;
        }
    }
    SDL_UnlockTexture(g_tex);
    SDL_RenderCopy(g_ren, g_tex, nullptr, nullptr);
    SDL_RenderPresent(g_ren);
}

static void Present(metalio_refresh_t kind) {
    if (!g_ren) return;
    if (g_eink && (kind == METALIO_REFRESH_CLEAN || kind == METALIO_REFRESH_FULL)) {
        Draw(false, true); // white
        SDL_Delay(70);
        Draw(true, true); // black
        SDL_Delay(70);
    }
    Draw();
}

// ---- The shell ---------------------------------------------------------------------------

static int64_t NowRealMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

class Sim : public PokemonApp::Host, public AppsApp::Host {
public:
    enum class Mode { Today, Explore, Pokemon, Reader, Typing, Apps };

    bool Init(const std::string& book_path) {
        SdFonts::Get().Scan();
        if (!book_.Open(book_path)) {
            std::fprintf(stderr, "cannot open book %s\n", book_path.c_str());
            return false;
        }
        bookmarks_.Load(book_.Path(), &book_);
        reader_.SetBookmarks(&bookmarks_);
        reader_.Open(&book_);
        return true;
    }

    void SetTimeScale(double s) { time_scale_ = s; }
    uint32_t NowMs() const { return static_cast<uint32_t>(base_ms_ + (NowRealMs() - real0_) * time_scale_); }
    void AdvanceClock(int64_t ms) { base_ms_ += ms; }

    void ShowExplore() {
        mode_ = Mode::Explore;
        ui::SetWifiState("");
        explore_.Show("Chưa đăng nhập", "Hôm nay 0 phút", PokemonApp::ExploreNote(true));
    }

    // The Hôm nay tab with only what the simulator has: the Pokémon card (when turned on in its settings).
    void ShowToday() {
        mode_ = Mode::Today;
        HomeView::Data d;
        const PokemonApp::HomeInfo pk = PokemonApp::Home(true);
        d.pokemon = pk.show;
        d.pokemon_species = pk.species;
        d.pokemon_name = pk.name;
        d.pokemon_notice = pk.notice;
        d.pokemon_level = pk.level;
        d.pokemon_hp = pk.hp;
        d.pokemon_max_hp = pk.max_hp;
        home_.Show(d);
    }

    void OpenReader() {
        mode_ = Mode::Reader;
        reader_.Show(METALIO_REFRESH_GRAY);
    }

    // Ứng dụng (the Lua apps): two simulators on one PC pair over UDP on 127.0.0.1.
    void AppsExit() override { ShowExplore(); }
    uint32_t AppsMillis() override { return NowMs(); }
    peer_link::Transport* AppsRadio() override {
        static link_radio::UdpTransport udp({{0x7F000001u, 47820}, {0x7F000001u, 47821}, {0x7F000001u, 47822},
                                             {0x7F000001u, 47823}},
                                            0, false);
        return &udp;
    }
    // The store reads the repository's apps/ folder in place of GitHub (no network here).
    bool AppsOnline(std::function<void()>, std::function<void()>) override { return true; }
    bool AppsFetch(const std::string& url, std::string* body, std::string* error) override {
        const size_t at = url.find("/apps/");
        std::FILE* f = at == std::string::npos || g_apps_mirror.empty() ? nullptr
                                                                         : std::fopen((g_apps_mirror + url.substr(at + 5)).c_str(), "rb");
        if (!f) {
            *error = "không có tệp " + url;
            return false;
        }
        body->clear();
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) body->append(buf, n);
        std::fclose(f);
        return true;
    }
    void OpenApps() {
        mode_ = Mode::Apps;
        apps_.Open();
    }
    bool OpenApp(const std::string& id) {
        mode_ = Mode::Apps;
        if (apps_.apps().empty()) apps_.Open();
        const bool ok = apps_.OpenApp(id);
        if (!ok) std::fprintf(stderr, "sim: no app \"%s\"\n", id.c_str());
        return ok;
    }
    void AppKey(const std::string& name) {
        if (mode_ != Mode::Apps) return;
        if (name == "back") apps_.Back();
        else if (name == "quit") apps_.ForceQuit();
        else apps_.Key(name.c_str());
    }
    AppsApp& apps() { return apps_; }

    // The pieces the app asks of its host.
    void PokemonExit() override {
        if (from_today_) ShowToday();
        else ShowExplore();
    }
    void PokemonWait(int ms) override {
        if (g_fx_shots) {
            char name[32];
            std::snprintf(name, sizeof(name), "/fx%02d.pgm", ++g_fx_count);
            SavePgm(g_shots + name);
        }
        if (g_ren) SDL_Delay(static_cast<Uint32>(ms));
    }
    void PokemonType(const std::string& title, const std::string& hint, const std::string& initial,
                     std::function<void(bool, const std::string&)> done) override {
        type_done_ = std::move(done);
        mode_ = Mode::Typing;
        note_.Open(hint, initial, title.c_str(), "Lưu ›", true, true);
        note_.Show();
    }

    // Script: the keyboard's result without touching keys (`type Name`, `cancel`).
    void FinishTyping(bool save, const std::string& text) {
        if (mode_ != Mode::Typing) return;
        auto done = std::move(type_done_);
        type_done_ = nullptr;
        mode_ = Mode::Pokemon;
        if (done) done(save, text);
    }

    // A tick: feed the game from the reader.
    void Tick() {
        if (mode_ == Mode::Apps) apps_.Tick();
        reading_.Poll(mode_ == Mode::Reader, reader_.TurnCount(), reader_.ProgressPercent(), NowMs());
    }

    void Touch(int x, int y, Gesture g) {
        switch (mode_) {
        case Mode::Today:
            if (g != Gesture::kTap) break;
            if (y >= ui::kTabBarY) {
                TabTo(ui::HitTab(x, y));
            } else if (home_.Hit(x, y) == HomeView::Item::kPokemon) {
                from_today_ = true;
                mode_ = Mode::Pokemon;
                app_.Open();
            }
            break;
        case Mode::Explore:
            if (explore_.Arranging() && y < ui::kTabBarY && (g == Gesture::kTap || g == Gesture::kLongPress)) {
                if (explore_.ArrangeTouch(x, y) == ExploreView::Arrange::kDone) ShowExplore();
                break;
            }
            if (g == Gesture::kLongPress && y < ui::kTabBarY) {
                if (explore_.Hit(x, y) != ExploreView::Item::kSwitchView) explore_.StartArrange(explore_.Hit(x, y));
                break;
            }
            if (g != Gesture::kTap) break;
            if (y >= ui::kTabBarY) {
                TabTo(ui::HitTab(x, y));
            } else if (explore_.Hit(x, y) == ExploreView::Item::kPokemon) {
                from_today_ = false;
                mode_ = Mode::Pokemon;
                app_.Open();
            } else if (explore_.Hit(x, y) == ExploreView::Item::kApps) {
                OpenApps();
            } else if (explore_.Hit(x, y) == ExploreView::Item::kSwitchView) {
                explore_.SwitchView();
                ShowExplore();
            }
            break;
        case Mode::Apps:
            apps_.Touch(x, y, g);
            break;
        case Mode::Pokemon:
            app_.Touch(x, y, g);
            break;
        case Mode::Reader:
            if (g != Gesture::kTap) break;
            if (y >= ui::kTabBarY) TabTo(ui::HitTab(x, y));
            else reader_.Turn(x > 342 ? 1 : -1);
            break;
        case Mode::Typing: {
            const NoteEditor::Result r = note_.Touch(x, y);
            if (r == NoteEditor::Result::Save || r == NoteEditor::Result::Cancel) {
                std::string text = r == NoteEditor::Result::Save ? note_.Text() : "";
                while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
                auto done = std::move(type_done_);
                type_done_ = nullptr;
                mode_ = Mode::Pokemon;
                if (done) done(r == NoteEditor::Result::Save, text);
            }
            break;
        }
        }
    }

    void TabTo(ui::Tab t) {
        if (t == ui::Tab::kToday) ShowToday();
        else if (t == ui::Tab::kLibrary) OpenReader();
        else if (t == ui::Tab::kExplore) ShowExplore();
    }

    // BOOT / Esc.
    void Back() {
        switch (mode_) {
        case Mode::Today:
        case Mode::Explore: break;
        case Mode::Pokemon: app_.Back(); break;
        case Mode::Apps: apps_.Back(); break;
        case Mode::Reader: ShowExplore(); break;
        case Mode::Typing: {
            auto done = std::move(type_done_);
            type_done_ = nullptr;
            mode_ = Mode::Pokemon;
            if (done) done(false, "");
            break;
        }
        }
    }

    // Debug: credit reading minutes at once (what long reading would do).
    void CreditMinutes(unsigned minutes) {
        pokemon::PokemonService& game = pokemon::devicePokemonService();
        if (!game.creditMinutes(static_cast<uint16_t>(minutes), static_cast<uint8_t>(reader_.ProgressPercent()))) {
            std::fprintf(stderr, "sim: no minutes credited (no companion yet?)\n");
        } else {
            std::fprintf(stderr, "sim: credited %u minutes\n", minutes);
        }
        if (mode_ == Mode::Pokemon) app_.Redraw();
        else if (mode_ == Mode::Explore) ShowExplore();
    }

    // Debug: forget the save.
    void ResetSave() {
        pokemon::devicePokemonService().reset();
        std::fprintf(stderr, "sim: save reset\n");
        if (mode_ == Mode::Pokemon) app_.Open();
        else if (mode_ == Mode::Explore) ShowExplore();
    }

    void Turn(int n) {
        if (mode_ != Mode::Reader) OpenReader();
        for (int i = 0; i < n; ++i) {
            reader_.Turn(1);
            AdvanceClock(static_cast<int64_t>(45000 / (time_scale_ > 0 ? 1 : 1))); // a page about every 45 s of reading
            Tick();
        }
    }

    // Script `monkey N`: N random actions (taps all over, swipes, BOOT, reading, the keyboard), to
    // shake out crashes and dead ends. The same --seed gives the same run.
    void Monkey(int steps, unsigned seed) {
        std::mt19937 rng(seed);
        int seen[64] = {};
        int stuck = 0;
        auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
        for (int i = 0; i < steps; ++i) {
            if (mode_ == Mode::Typing) { // finish the keyboard one way or the other
                FinishTyping(pick(2) == 0, pick(3) == 0 ? "" : "Monkey");
                continue;
            }
            const int r = pick(100);
            // Half of the taps land in the lower half, where the buttons of prompts and battles are.
            if (r < 72) Touch(pick(684), pick(2) ? 700 + pick(516) : pick(1216), Gesture::kTap);
            else if (r < 80) Back();
            else if (r < 85) Touch(342, 600, pick(2) ? Gesture::kSwipeLeft : Gesture::kSwipeRight);
            else if (r < 89) CreditMinutes(30);
            else if (r < 93) Turn(1 + pick(5));
            else if (r < 96) ShowToday();
            else if (r < 99) ShowExplore();
            else if (mode_ == Mode::Pokemon) Back();
            Tick();
            if (mode_ == Mode::Pokemon && app_.ScreenIndex() < 64) ++seen[app_.ScreenIndex()];
            // Every so often: BOOT must lead out of the game (a battle is left with Run, not BOOT).
            if (i % 250 == 249 && mode_ == Mode::Pokemon && !app_.InBattle()) {
                const int from = app_.ScreenIndex();
                for (int k = 0; k < 15 && mode_ == Mode::Pokemon; ++k) Back();
                if (mode_ == Mode::Pokemon && mode_ != Mode::Typing) {
                    std::fprintf(stderr, "MONKEY STUCK: BOOT x15 from screen %d stays in screen %d\n", from, app_.ScreenIndex());
                    ++stuck;
                }
            }
        }
        std::fprintf(stderr, "MONKEY screens:");
        for (int k = 0; k < 64; ++k) if (seen[k]) std::fprintf(stderr, " %d:%d", k, seen[k]);
        std::fprintf(stderr, "\nMONKEY stuck: %d\n", stuck);
    }

    Mode mode() const { return mode_; }

private:
    TxtBook book_;
    Bookmarks bookmarks_;
    ReaderView reader_;
    ExploreView explore_;
    HomeView home_;
    bool from_today_ = false;
    NoteEditor note_;
    PokemonApp app_{*this};
    AppsApp apps_{*this};
    PokemonReading reading_;
    Mode mode_ = Mode::Explore;
    std::function<void(bool, const std::string&)> type_done_;
    double time_scale_ = 1;
    int64_t base_ms_ = 1000, real0_ = NowRealMs();
};

// ---- Script steps and the event loop -------------------------------------------------------

std::string g_shots = "/tmp/inkdesk-sim";
static unsigned g_seed = 1;
std::string g_apps_mirror; // --apps-mirror: the repository's apps/ standing in for GitHub

static bool RunStep(Sim& sim, const std::string& step) {
    std::istringstream in(step);
    std::string cmd;
    in >> cmd;
    int a = 0, b = 0, c = 0, d = 0;
    char comma;
    if (cmd == "tap") {
        in >> a >> comma >> b;
        sim.Touch(a, b, Gesture::kTap);
    } else if (cmd == "swipe") {
        in >> a >> comma >> b >> comma >> c >> comma >> d;
        sim.Touch(a, b, ClassifyGesture(a, b, c, d, 150 * 1000));
    } else if (cmd == "hold") {
        in >> a >> comma >> b;
        sim.Touch(a, b, Gesture::kLongPress);
    } else if (cmd == "key") {
        in >> cmd;
        if (cmd == "back") sim.Back();
    } else if (cmd == "type") {
        std::string text;
        std::getline(in >> std::ws, text);
        sim.FinishTyping(true, text);
    } else if (cmd == "cancel") {
        sim.FinishTyping(false, "");
    } else if (cmd == "turns") {
        in >> a;
        sim.Turn(a);
    } else if (cmd == "minutes") {
        in >> a;
        sim.CreditMinutes(a);
    } else if (cmd == "time") {
        in >> a;
        sim.AdvanceClock(a);
    } else if (cmd == "monkey") {
        in >> a;
        sim.Monkey(a, g_seed);
    } else if (cmd == "fxshots") {
        g_fx_shots = true;
    } else if (cmd == "apps") {
        sim.OpenApps();
    } else if (cmd == "app") {
        std::string id;
        in >> id;
        sim.OpenApp(id);
    } else if (cmd == "ukey") {
        std::string name;
        in >> name;
        sim.AppKey(name);
    } else if (cmd == "wait") {
        in >> a;
        for (int64_t end = NowRealMs() + a; NowRealMs() < end;) {
            sim.Tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    } else if (cmd == "store") {
        sim.OpenApps();
        sim.apps().OpenStore();
    } else if (cmd == "apperror") {
        std::fprintf(stderr, "sim: app error: %s\n", sim.apps().Error().empty() ? "(none)" : sim.apps().Error().c_str());
    } else if (cmd == "today") {
        sim.ShowToday();
    } else if (cmd == "explore") {
        sim.ShowExplore();
    } else if (cmd == "reader") {
        sim.OpenReader();
    } else if (cmd == "reset") {
        sim.ResetSave();
    } else if (cmd == "shot") {
        std::string name;
        in >> name;
        SavePgm(g_shots + "/" + name + ".pgm");
    } else if (!cmd.empty()) {
        std::fprintf(stderr, "sim: unknown step \"%s\"\n", step.c_str());
        return false;
    }
    sim.Tick();
    return true;
}

static void RunScript(Sim& sim, const std::string& script) {
    size_t pos = 0;
    while (pos <= script.size()) {
        size_t end = script.find(';', pos);
        if (end == std::string::npos) end = script.size();
        std::string step = script.substr(pos, end - pos);
        pos = end + 1;
        const size_t first = step.find_first_not_of(' ');
        if (first == std::string::npos) continue;
        RunStep(sim, step.substr(first));
    }
}

int main(int argc, char** argv) {
    std::string book, script;
    double zoom = 0.62, time_scale = 1;
    unsigned seed = static_cast<unsigned>(std::time(nullptr));
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--shots" && more) g_shots = argv[++i];
        else if (a == "--book" && more) book = argv[++i];
        else if (a == "--script" && more) script = argv[++i];
        else if (a == "--zoom" && more) zoom = std::atof(argv[++i]);
        else if (a == "--time-scale" && more) time_scale = std::atof(argv[++i]);
        else if (a == "--seed" && more) seed = static_cast<unsigned>(std::atoi(argv[++i]));
        else if (a == "--sd" && more) ++i; // handled by sim.sh (the card is fixed at build time)
        else if (a == "--eink") g_eink = true;
        else if (a == "--apps-mirror" && more) g_apps_mirror = argv[++i];
    }
    std::srand(seed);
    g_seed = seed;
    pokemon::initPokemonStorage(METALIO_SD_MOUNT);
    metalio_panel_clear();

    Sim sim;
    sim.SetTimeScale(time_scale);
    if (!sim.Init(book)) return 1;

    const bool headless = !script.empty();
    if (!headless) {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
            return 1;
        }
        g_win = SDL_CreateWindow("inkdesk simulator", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                 static_cast<int>(684 * zoom), static_cast<int>(1216 * zoom), SDL_WINDOW_SHOWN);
        g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 684, 1216);
    }

    sim.ShowExplore();
    if (headless) {
        RunScript(sim, script);
        return 0;
    }

    bool down = false, running = true;
    int x0 = 0, y0 = 0;
    int64_t t0 = 0;
    int shot = 0;
    while (running) {
        SDL_Event e;
        while (SDL_WaitEventTimeout(&e, 100)) {
            const auto to_x = [&](int px) { return static_cast<int>(px / zoom); };
            if (e.type == SDL_QUIT) running = false;
            else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                down = true;
                x0 = to_x(e.button.x);
                y0 = to_x(e.button.y);
                t0 = NowRealMs();
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT && down) {
                down = false;
                const int x1 = to_x(e.button.x), y1 = to_x(e.button.y);
                sim.Touch(x0, y0, ClassifyGesture(x0, y0, x1, y1, (NowRealMs() - t0) * 1000));
            } else if (e.type == SDL_KEYDOWN) {
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE:
                case SDLK_BACKSPACE: sim.Back(); break;
                case SDLK_UP:
                    if (sim.mode() == Sim::Mode::Apps) sim.AppKey("up");
                    break;
                case SDLK_DOWN:
                    if (sim.mode() == Sim::Mode::Apps) sim.AppKey("down");
                    break;
                case SDLK_RETURN:
                    if (sim.mode() == Sim::Mode::Apps) sim.AppKey("confirm");
                    break;
                case SDLK_SPACE:
                case SDLK_RIGHT:
                case SDLK_PAGEDOWN:
                    if (sim.mode() == Sim::Mode::Apps) sim.AppKey("right");
                    else sim.Touch(600, 500, Gesture::kTap);
                    break;
                case SDLK_LEFT:
                case SDLK_PAGEUP:
                    if (sim.mode() == Sim::Mode::Apps) sim.AppKey("left");
                    else sim.Touch(60, 500, Gesture::kTap);
                    break;
                case SDLK_m: sim.CreditMinutes(30); break;
                case SDLK_r: sim.ResetSave(); break;
                case SDLK_s: {
                    char name[64];
                    std::snprintf(name, sizeof(name), "/shot%03d.pgm", ++shot);
                    SavePgm(g_shots + name);
                    std::fprintf(stderr, "saved %s%s\n", g_shots.c_str(), name);
                    break;
                }
                case SDLK_q: running = false; break;
                default: break;
                }
            }
            sim.Tick();
        }
        sim.Tick();
    }
    SDL_Quit();
    return 0;
}
