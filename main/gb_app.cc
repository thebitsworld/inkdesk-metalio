#include "gb_app.h"

#include <cstdio>
#include <ctime>
#include <sys/stat.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "gamepad.h"
#include "gb_layout.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_touch.h"
#include "settings.h"
#include "ui.h"

#if __has_include("gamepad_view.h")
#include "gamepad_view.h"
#define GB_HAVE_GAMEPAD_VIEW 1
#else
#define GB_HAVE_GAMEPAD_VIEW 0
#endif

#define TAG "GameBoy"

using namespace ui;

namespace {

enum Key { kBoot = 0, kVolUp = 1, kVolDown = 2, kPower = 3 };
constexpr int64_t kTouchKeyLongUs = 500 * 1000; // as the app's touch keys
constexpr int kSwipePx = 120;

// The touch keys under the screen (raw y 1600, x 100 / 200 / 300; app_main TouchKeyAt).
int TouchKeyAt(int raw_x, int raw_y) {
    if (raw_y < 1560 || raw_y > 1640) return -1;
    for (int i = 0; i < 3; ++i) {
        const int dx = raw_x - (i + 1) * 100;
        if (dx >= -40 && dx <= 40) return i;
    }
    return -1;
}

int64_t Now() { return esp_timer_get_time(); }

void Banner(const std::string& text) {
    const Rect r{kPad, kH / 2 - 60, kW - 2 * kPad, 120};
    RoundFill(r, 16, kWhite);
    RoundFrame(r, 16, 3, kBlack);
    TextMiddle(UiSize::kBodyBold, text, r, true);
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, r.x, r.y, r.w, r.h);
}

std::string FileName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// "lúc 14:05 29/11" for a file's time, empty when it is not there.
std::string FileTime(const std::string& path) {
    struct stat st = {};
    if (stat(path.c_str(), &st) != 0) return {};
    struct tm t = {};
    localtime_r(&st.st_mtime, &t);
    char buf[40];
    strftime(buf, sizeof(buf), "lúc %H:%M %d/%m", &t);
    return buf;
}

// The menu's speed line from the last stretch of play: pictures a second on
// the panel, the emulator's frames a second, and with the fast screen the
// panel scans a second while something moved.
std::string SpeedNote(const GbGame::Stats& st) {
    if (st.seconds < 2) return "Hoặc bấm BOOT";
    char buf[120];
    if (st.pulse) {
        snprintf(buf, sizeof(buf), "Vừa rồi: %.0f hình/giây, quét %.0f lần/giây (giả lập %.1f)",
                 static_cast<double>(st.pictures), static_cast<double>(st.scans), static_cast<double>(st.emulated));
    } else {
        snprintf(buf, sizeof(buf), "Vừa rồi: %.1f hình/giây (giả lập %.1f khung/giây)",
                 static_cast<double>(st.pictures), static_cast<double>(st.emulated));
    }
    return buf;
}

// Edges of BOOT and the volume keys.
struct Keys {
    bool was[3] = {};
    void Sync() {
        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) was[k] = MetalioKeys_IsDown(k);
    }
    /** Bit k: key k went down since the last call. */
    int Pressed() {
        MetalioKeys_TakeEdge();
        int p = 0;
        for (int k = 0; k < 3; ++k) {
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was[k]) p |= 1 << k;
            was[k] = down;
        }
        return p;
    }
};

} // namespace

void GbApp::WaitRelease() {
    metalio_touch_point_t p;
    while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10));
}

GbApp::Exit GbApp::Run(bool sd_ok) {
    sd_ok_ = sd_ok;
    message_.clear();
    if (sd_ok) {
        mkdir(kGamesDir, 0775);
        mkdir(METALIO_SD_MOUNT "/.inkdesk", 0775);
        store_.Load();
    }
    const Exit e = RunLibrary();
    // BOOT still down would reach the app's key loop as a fresh press.
    for (int i = 0; i < 100 && MetalioKeys_IsDown(kBoot); ++i) vTaskDelay(pdMS_TO_TICKS(20));
    return e;
}

void GbApp::SaveNow() {
    if (game_.IsOpen()) game_.SaveBattery();
}

std::string GbApp::GamepadNote() const {
    Gamepad& pad = Gamepad::Get();
    const std::string name = pad.Name();
    if (pad.Connected()) return "Đã kết nối: " + name;
    if (!name.empty()) return "Đã ghép: " + name + " (kết nối khi vào game)";
    return "Chưa ghép tay cầm nào";
}

void GbApp::GamepadScreen() {
#if GB_HAVE_GAMEPAD_VIEW
    GamepadView().Run();
#else
    Banner("Chức năng tay cầm chưa có trong bản này");
    vTaskDelay(pdMS_TO_TICKS(1500));
#endif
    last_input_ = Now();
}

// ---- Standby and power -------------------------------------------------------

void GbApp::Standby() {
    const bool playing = game_.IsOpen();
    if (playing) {
        game_.Pause();
        game_.SaveBattery();
        game_.SaveState(game_.ResumePath()); // the device may power off while resting
    }
    Gamepad::Get().Stop();
    host_.Standby();
    if (playing) {
        remove(game_.ResumePath().c_str()); // woken: the game is still here
        game_.SyncRtc();
        Gamepad::Get().Start();
    }
    last_input_ = Now();
}

void GbApp::PowerOff() {
    ESP_LOGW(TAG, "power long press: saving, then the power-off pulse");
    if (game_.IsOpen()) {
        game_.Pause();
        game_.SaveBattery();
    }
    Gamepad::Get().Stop();
    host_.BeforePowerOff(); // the app's off screen too
    metalio_bsp_power_off_pulse();
    vTaskDelay(pdMS_TO_TICKS(3000)); // still here (USB power): carry on
    if (game_.IsOpen()) Gamepad::Get().Start();
}

// ---- Library -----------------------------------------------------------------

GbApp::Exit GbApp::RunLibrary() {
    std::vector<GbGameFile> games = sd_ok_ ? ScanGames(kGamesDir, store_) : std::vector<GbGameFile>{};
    if (!sd_ok_) message_ = "Cần thẻ nhớ: trò chơi nằm trong thư mục \"games\" trên thẻ.";
    auto show = [&]() { library_.Show(games, store_, GamepadNote(), message_); };
    show();
    Keys keys;
    keys.Sync();
    last_input_ = Now();
    while (true) {
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            last_input_ = Now();
            const int64_t down_at = Now();
            const metalio_touch_point_t start = p;
            metalio_touch_point_t last = p;
            while (metalio_touch_read(&p)) {
                last = p;
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            if (const int key = TouchKeyAt(start.raw_x, start.raw_y); key >= 0) {
                if (key == 0) return Now() - down_at >= kTouchKeyLongUs ? Exit::kHome : Exit::kBack;
                library_.Page(key == 1 ? -1 : 1, 0);
                show();
                continue;
            }
            const int dx = last.x - start.start_x;
            if (dx <= -kSwipePx || dx >= kSwipePx) {
                library_.Page(dx < 0 ? 1 : -1, 0);
                show();
                continue;
            }
            int index = -1;
            switch (library_.At(start.start_x, start.start_y, &index)) {
            case GbLibraryView::Hit::kBack:
                return Exit::kBack;
            case GbLibraryView::Hit::kGamepad:
                GamepadScreen();
                show();
                break;
            case GbLibraryView::Hit::kStar: {
                const GbGameFile& g = games[index];
                store_.SetFavourite(g.name, !g.favourite);
                store_.Save();
                games = ScanGames(kGamesDir, store_);
                show();
                break;
            }
            case GbLibraryView::Hit::kGame: {
                const bool home = Play(std::string(kGamesDir) + "/" + games[index].name);
                if (home) return Exit::kHome;
                games = ScanGames(kGamesDir, store_);
                show();
                keys.Sync();
                break;
            }
            default:
                break;
            }
        }
        const int pressed = keys.Pressed();
        if (pressed) last_input_ = Now();
        if (pressed & (1 << kBoot)) return Exit::kBack;
        if (pressed & ((1 << kVolUp) | (1 << kVolDown))) {
            library_.Page(pressed & (1 << kVolUp) ? -1 : 1, 0);
            show();
        }
        if (MetalioKeys_TakePowerClick()) {
            last_input_ = Now();
            host_.PowerClick();
        }
        if (MetalioKeys_TakeShutdownPulse()) {
            PowerOff();
            show(); // still running (USB power): the off screen gone
        }
        if (Now() - last_input_ >= Settings::Get().StandbyAfterUs()) {
            Standby();
            show();
            keys.Sync();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ---- Game --------------------------------------------------------------------

bool GbApp::Play(const std::string& rom_path) {
    message_.clear();
    Banner("Đang mở trò chơi…");
    host_.WifiOff();
    const std::string err = game_.Open(rom_path);
    const std::string name = FileName(rom_path);
    if (!err.empty()) {
        ESP_LOGW(TAG, "%s: %s", name.c_str(), err.c_str());
        message_ = name + ": " + err;
        return false;
    }
    store_.Played(name);
    store_.Save();
    Gamepad& pad = Gamepad::Get();
    pad.Start();
    pad.TakeMenuPress();
    game_.DrawScreen();
    game_.Resume();

    Keys keys;
    keys.Sync();
    last_input_ = Now();
    int64_t last_save = Now();
    bool touching = false;
    int64_t touch_at = 0;
    metalio_touch_point_t touch_start = {};
    bool home = false;
    bool leave = false;
    while (!leave) {
        const int64_t now = Now();
        bool menu = false;
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            if (!touching) {
                touching = true;
                touch_at = now;
                touch_start = p;
            }
            last_input_ = now;
        } else if (touching) { // lifted: the taps that are not game buttons
            touching = false;
            const int key = TouchKeyAt(touch_start.raw_x, touch_start.raw_y);
            if (key == 0) {
                if (now - touch_at >= kTouchKeyLongUs) {
                    home = leave = true;
                    continue;
                }
                menu = true;
            } else if (key < 0 && gb::kMenuButton.Hit(touch_start.start_x, touch_start.start_y, 12)) {
                menu = true;
            }
        }
        const int pressed = keys.Pressed();
        if (pressed & (1 << kBoot)) menu = true;
        const uint8_t key_buttons = static_cast<uint8_t>((MetalioKeys_IsDown(kVolUp) ? GB_EMU_A : 0) |
                                                         (MetalioKeys_IsDown(kVolDown) ? GB_EMU_B : 0));
        game_.SetKeyButtons(key_buttons);
        const uint8_t pad_buttons = pad.Buttons();
        game_.SetPadButtons(pad_buttons);
        if (pad.TakeMenuPress()) menu = true;
        if (pressed || key_buttons || pad_buttons) last_input_ = now;

        if (MetalioKeys_TakePowerClick()) {
            last_input_ = now;
            host_.PowerClick();
        }
        if (MetalioKeys_TakeShutdownPulse()) {
            PowerOff();
            game_.DrawScreen();
            game_.Resume();
        }
        std::string why;
        if (game_.Failed(&why)) {
            message_ = name + ": " + why;
            break;
        }
        if (now - last_input_ >= Settings::Get().StandbyAfterUs()) {
            Standby();
            game_.DrawScreen();
            game_.Resume();
            keys.Sync();
            continue;
        }
        if (game_.Dirty() && now - last_save >= kAutoSaveUs) {
            game_.SaveBattery();
            last_save = Now();
        }
        if (menu) {
            game_.SetKeyButtons(0);
            game_.SetPadButtons(0);
            game_.Pause();
            game_.SaveBattery();
            last_save = Now();
            const MenuChoice c = Menu();
            if (c == MenuChoice::kResume) {
                game_.DrawScreen();
                game_.Resume();
                keys.Sync();
                pad.TakeMenuPress();
            } else {
                home = c == MenuChoice::kHome;
                leave = true;
            }
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    game_.Pause();
    game_.Close(); // writes the .sav
    pad.Stop();
    WaitRelease();
    return home;
}

GbApp::MenuChoice GbApp::Menu() {
    enum Row { kResumeRow, kSaveRow, kLoadRow, kCleanRow, kScreenRow, kGrayRow, kPadRow, kQuitRow, kRows };
    constexpr int kRowH = 100;
    std::string note;
    Rect rows[kRows];
    auto draw = [&]() {
        metalio_panel_set_rotation(0);
        metalio_panel_clear();
        StatusBar();
        int y = Header(game_.Title(), true, "Tạm dừng");
        const std::string saved = FileTime(game_.QuickPath());
        const bool fast = Settings::Get().Index(Setting::kGameScreen) == 1;
        const struct {
            const char* label;
            std::string note;
            std::string value;
        } items[kRows] = {
            {"Tiếp tục chơi", SpeedNote(game_.LastStats()), ""},
            {"Lưu nhanh", saved.empty() ? "Lưu cả trò chơi lúc này" : "Thay bản lưu nhanh " + saved, ""},
            {"Tải bản lưu nhanh", saved.empty() ? "Chưa có bản lưu nhanh" : "Về lúc đã lưu (" + saved + ")", ""},
            {"Làm sạch màn hình", "Xoá bóng mờ trên hình game", ""},
            {"Màn hình game", fast ? "Quét liên tục (thử nghiệm)" : "Từng hình rõ nét", fast ? "Nhanh" : "Ổn định"},
            {"Mức xám game", "Độ sáng hai mức xám; chạm để đổi",
             Settings::Get().ValueText(Setting::kGameGrays)},
            {"Tay cầm Bluetooth", GamepadNote(), ""},
            {"Thoát trò chơi", "Bản lưu pin (.sav) được ghi trước khi thoát", ""},
        };
        y += 8;
        for (int i = 0; i < kRows; ++i) {
            rows[i] = ValueRow(y, kRowH, items[i].label, items[i].note, items[i].value, i != kResumeRow);
            HLine(kPad, y + kRowH - 1, kW - 2 * kPad, 1, kRule);
            y += kRowH;
        }
        // TODO(gameboy-sound): a "Âm thanh" row once the APU is in (gb_emu README).
        if (!note.empty()) TextCenter(UiSize::kBodyBold, note, kW / 2, y + 60);
        TextCenter(UiSize::kCaption, "Âm thanh: chưa có trong bản này", kW / 2, kH - 30, kInk2);
        metalio_panel_refresh(METALIO_REFRESH_GRAY);
    };
    draw();
    Keys keys;
    keys.Sync();
    Gamepad& pad = Gamepad::Get();
    pad.TakeMenuPress();
    last_input_ = Now();
    while (true) {
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            last_input_ = Now();
            const int64_t down_at = Now();
            const metalio_touch_point_t start = p;
            WaitRelease();
            if (const int key = TouchKeyAt(start.raw_x, start.raw_y); key >= 0) {
                if (key == 0) return Now() - down_at >= kTouchKeyLongUs ? MenuChoice::kHome : MenuChoice::kResume;
                continue;
            }
            if (BackButton().Hit(start.start_x, start.start_y, 16)) return MenuChoice::kResume;
            int hit = -1;
            for (int i = 0; i < kRows; ++i) {
                if (rows[i].Hit(start.start_x, start.start_y)) hit = i;
            }
            switch (hit) {
            case kResumeRow:
                return MenuChoice::kResume;
            case kSaveRow:
                Banner("Đang lưu…");
                note = game_.SaveState(game_.QuickPath()) ? "Đã lưu nhanh." : "Không lưu được (thẻ nhớ?).";
                draw();
                break;
            case kLoadRow:
                if (FileTime(game_.QuickPath()).empty()) break;
                Banner("Đang tải…");
                if (game_.LoadState(game_.QuickPath())) return MenuChoice::kResume;
                note = "Bản lưu nhanh hỏng hoặc của trò chơi khác.";
                draw();
                break;
            case kCleanRow:
                game_.RequestClean();
                return MenuChoice::kResume;
            case kScreenRow: // the drawer reads it when play resumes
                Settings::Get().Cycle(Setting::kGameScreen);
                note = Settings::Get().Index(Setting::kGameScreen) == 1
                           ? "Nhanh: mượt hơn, có vệt mờ."
                           : "Ổn định: hình rõ, ~6 hình/giây.";
                draw();
                break;
            case kGrayRow: // applied by the full refresh when play resumes (GbGame::DrawScreen)
                Settings::Get().Cycle(Setting::kGameGrays);
                note = std::string("Mức xám: ") + Settings::Get().ValueText(Setting::kGameGrays) +
                       " (thấy khi chơi tiếp).";
                draw();
                break;
            case kPadRow:
                GamepadScreen();
                pad.Start(); // the screen may have stopped the radio
                draw();
                break;
            case kQuitRow:
                return MenuChoice::kQuit;
            default:
                break;
            }
        }
        if (keys.Pressed() & (1 << kBoot)) return MenuChoice::kResume;
        if (pad.TakeMenuPress()) return MenuChoice::kResume;
        if (MetalioKeys_TakePowerClick()) {
            last_input_ = Now();
            host_.PowerClick();
        }
        if (MetalioKeys_TakeShutdownPulse()) {
            PowerOff();
            draw(); // still running (USB power): the off screen gone
        }
        if (Now() - last_input_ >= Settings::Get().StandbyAfterUs()) {
            Standby();
            draw();
            keys.Sync();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
