// inkdesk app.
//
// Boot: mount the SD card, reopen the last book at its saved position, or
// show the library.
// Library: touch a book to open it; Vol+/Vol- page the list; BOOT: Hôm nay.
// Reader: touch right half / Vol- next page, left half / Vol+ previous page,
//   middle of the page: table of contents; BOOT returns to the library.
//   Every 8th turn is a clean refresh. Hold a word (0.6 s, it buzzes) and
//   let go, or slide to another word first: the words between are selected
//   and a bar offers Tô sáng (highlight) / Ghi chú (note) / Xoá / Huỷ.
// Note: the highlight's note with an on-screen Telex keyboard; "Lưu" keeps
//   it, "Huỷ" or BOOT drops the changes.
// Contents: touch a chapter to jump there, the header or BOOT to go back;
//   "Tô sáng" (top right) lists the book's highlights; Vol+/Vol- page the list.
// Highlights: touch one to go to it; the header or BOOT goes back.
// Everywhere: short power press does what "Phím và cử chỉ" sets for it (the
//   frontlight by default; sleep and the quick panel outside a book too, a
//   book-only action switches the light there); long press (3 s)
//   sends the vendor power-off pulse. Status is logged every 10 s.
// Standby: after 5 minutes without touch or keys (not in USB mode) a band "Đang nghỉ" covers the bottom of the screen and the
//   device light-sleeps in 60 s slices; the power key wakes it (without
//   switching the frontlight). After 30 minutes of standby it powers off.

#include "bookmarks.h"
#include "book_search.h"
#include "book_server.h"
#include "clock_view.h"
#include "wifi.h"
#include "wifi_view.h"
#include "http.h"
#include "kosync.h"
#include "kosync_map.h"
#include "net_util.h"
#include "opds.h"
#include "panel_view.h"
#include "sd_fonts.h"
#include "dictionary.h"
#include "PokemonDevice.h"
#include "pokemon_app.h"
#include "pokemon_reading.h"
#include "reading_stats.h"
#include "stats_view.h"
#include "metalio_rtc.h"
#include "fonts.h"
#include "highlights.h"
#include "highlights_view.h"
#include "metalio_bsp_hooks.h"
#include "note_editor.h"
#include "frontlight.h"
#include "library_view.h"
#include "metalio_accel.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_touch.h"
#include "metalio_vibe.h"
#include "reader_view.h"
#include "settings.h"
#include "settings_view.h"
#include "sleep_image.h"
#include "toc_view.h"
#include "txt_book.h"
#include "usb_view.h"
#include "explore_view.h"
#include "apps_app.h"
#include "link_radio.h"
#include "lua_task.h"
#include "recorder_view.h"
#include "ai_answer_view.h"
#include "ai_picker.h"
#include "ai_provider.h"
#include "ai_settings_view.h"
#include "assistant_view.h"
#include <esp_random.h>
#include "ai_config.h"
#include "ai_proto.h"
#include "gb_app.h"
#include "file_ops.h"
#include "files_view.h"
#include "gesture.h"
#include "home_view.h"
#include "quick_panel.h"
#include "safe_file.h"
#include "updater.h"
#include "logbook.h"
#include "desk_service.h"
#include "desk_view.h"
#include "key_map.h"
#include "ui.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <string>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#define TAG "inkdesk"


namespace {

enum Key { kBoot = 0, kVolUp = 1, kVolDown = 2, kPower = 3 };
enum class Mode {
    Library, Reader, Toc, Highlights, NoteEdit, Usb, Settings, Clock, Stats, Wifi, Transfer,
    Kosync,     // the KOReader sync account (Wi-Fi screen)
    SyncChoice, // a book's place here and on the server differ: pick one
    Opds,       // online libraries: the catalogues, then a feed's entries
    OpdsBook,   // one book of a feed: download, read
    Today,      // the "Hôm nay" tab
    Explore,    // the "Khám phá" tab
    LibHold,    // the sheet of a held book over the library
    Quick,      // the quick panel over another screen (quick_under_)
    Desk,       // Desk's pages (clock, month, PC, Pomodoro)
    Update,     // firmware update (Settings › Cập nhật phần mềm)
    Files,      // the file manager (Thêm › Quản lý tệp)
    Pokemon,    // Thêm › Pokémon: choosing the first companion, then its card
    Apps,       // Thêm › Ứng dụng: the Lua apps on the card (apps_app.h)
    AiSettings, // Cài đặt › Trợ lý AI
    AiPaste,    // its Wi-Fi page for pasting keys from a phone (QR code)
    Game,       // Thêm › Game Boy (gb_app.h; owns the loop while open, standby through GbHost)
};

// Where the KOSync and OPDS screens go back to.
enum class NetFrom { Wifi, Settings, Explore };

constexpr int64_t kLongPressUs = 600 * 1000; // hold this long on a word to select it
constexpr int64_t kTouchKeyLongUs = 500 * 1000; // a held touch key (vendor: 500 ms)

// The three touch keys under the screen: the panel reports them past the
// display, at raw y 1600 and x 100 / 200 / 300 (vendor config.h,
// TOUCH_VK_*). Returns 0 left, 1 middle, 2 right, or -1.
int TouchKeyAt(int raw_x, int raw_y) {
    constexpr int kY = 1600, kTol = 40;
    if (raw_y < kY - kTol || raw_y > kY + kTol) return -1;
    for (int i = 0; i < 3; ++i) {
        const int dx = raw_x - (i + 1) * 100;
        if (dx >= -kTol && dx <= kTol) return i;
    }
    return -1;
}

// Every press the touch feed task sees, in order, for the on-screen
// keyboard: the driver's own latch keeps only one press missed during a
// panel update, and typing is faster than a refresh. One producer (the feed
// task's sample callback), one consumer (the main loop).
class PressQueue {
public:
    void Push(int x, int y) {
        const int h = head_.load(std::memory_order_relaxed);
        const int next = (h + 1) % kSize;
        if (next == tail_.load(std::memory_order_acquire)) return; // full: drop
        xs_[h] = x;
        ys_[h] = y;
        head_.store(next, std::memory_order_release);
    }
    bool Pop(int* x, int* y) {
        const int t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return false;
        *x = xs_[t];
        *y = ys_[t];
        tail_.store((t + 1) % kSize, std::memory_order_release);
        return true;
    }
    void Clear() { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); }

private:
    static constexpr int kSize = 32;
    std::atomic<int> head_{0}, tail_{0};
    int xs_[kSize] = {}, ys_[kSize] = {};
};

PressQueue g_presses;
uint32_t g_contacts_down = 0; // touch IDs down at the last sample (touch feed task only)

std::atomic<int> g_press_count{0}; // presses seen by the feed task (to compare with keys applied)
std::atomic<int> g_lift_taps{0};   // of those, taps seen only at their lift

struct LastLift {
    int id = -1, x = 0, y = 0;
};
LastLift g_last_lift; // touch feed task only

// Touch feed task, every sample: a touch ID that was not down before is a
// press, also while another finger is still on the glass (fast typing). A
// lift of an ID never seen down is a tap that began and ended between two
// samples: a press too. The chip repeats its last lift until the next touch,
// so each lift counts once.
void OnTouchContacts(int n, const int* ids, const int* lx, const int* ly, const bool* lifted) {
    GbTouchContacts(n, ids, lx, ly, lifted); // the Game Boy's held buttons (nothing outside a game)
    uint32_t down = 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t bit = 1u << (ids[i] & 0x0F);
        if (lifted[i]) {
            const bool repeat = g_last_lift.id == ids[i] && g_last_lift.x == lx[i] && g_last_lift.y == ly[i];
            if (!repeat) {
                if (!(g_contacts_down & bit)) {
                    g_presses.Push(lx[i], ly[i]);
                    g_press_count.fetch_add(1, std::memory_order_relaxed);
                    g_lift_taps.fetch_add(1, std::memory_order_relaxed);
                }
                g_last_lift = {ids[i], lx[i], ly[i]};
            }
            continue;
        }
        if (!(g_contacts_down & bit)) {
            g_presses.Push(lx[i], ly[i]);
            g_press_count.fetch_add(1, std::memory_order_relaxed);
        }
        down |= bit;
    }
    g_contacts_down = down;
}

bool MountSd() {
    if (metalio_sd_mount() != ESP_OK) return false;
    mkdir(METALIO_SD_MOUNT "/books", 0775); // so the folder is there when the card shows up on a PC
    pokemon::initPokemonStorage(METALIO_SD_MOUNT); // game saves: /sd/.inkdesk/pokemon
    return true;
}

void InitNvs() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // A different firmware's NVS layout (dpReader, stock): start fresh.
        ESP_LOGW(TAG, "NVS unusable (%s), erasing", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void LogStatus() {
    // Sampled by the BSP's battery monitor task.
    const metalio_battery_t battery = metalio_battery();
    const int level = battery.level;
    const bool charging = battery.charging;
    const unsigned mv = static_cast<unsigned>(battery.mv);
    int gx = 0, gy = 0, gz = 0;
    const bool accel = MetalioAccel_GetAppGravity(&gx, &gy, &gz);
    const time_t now = time(nullptr);
    struct tm utc = {};
    gmtime_r(&now, &utc);
    ESP_LOGI(TAG, "battery=%d%% %u mV charging=%d | utc=%04d-%02d-%02d %02d:%02d:%02d | accel=%s %d,%d,%d | heap int=%u psram=%u",
             level, static_cast<unsigned>(mv), charging, utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour,
             utc.tm_min, utc.tm_sec, accel ? "ok" : "n/a", gx, gy, gz,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

} // namespace

// Battery protection (cx25601n.cc) is about to cut the battery: say so on the
// panel, which keeps the message after power is gone. Runs in the charger's
// shutdown task; skipped in standby, when the panel is parked.
extern "C" bool metalio_bsp_show_low_battery_notice(bool low_voltage) {
    if (metalio_standby_active()) return false;
    TextPage ui(UiFont());
    constexpr int kH = 160;
    const int y = METALIO_LOGICAL_H - kH;
    metalio_panel_fill_rect(0, y, METALIO_LOGICAL_W, kH, 15);
    metalio_panel_fill_rect(0, y, METALIO_LOGICAL_W, 4, 0);
    const char* line1 = "Pin đã cạn: máy tự tắt.";
    const char* line2 = low_voltage ? "Hãy cắm sạc trước khi bật lại." : "Hãy sạc pin rồi bật lại.";
    ui.DrawLine(line1, (METALIO_LOGICAL_W - ui.MeasureLine(line1)) / 2, y + 64);
    ui.DrawLine(line2, (METALIO_LOGICAL_W - ui.MeasureLine(line2)) / 2, y + 116);
    Frontlight::GetInstance().ForceAllLow();
    return metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, y, METALIO_LOGICAL_W, kH) == ESP_OK;
}

namespace {

class App {
public:
    // What the keyboard is typing for a network screen (FinishTyping).
    enum class Typing { None, KoServer, KoUser, KoPass, OpdsUrl, OpdsSearch, LibrarySearch, DeskCity, DeskAgent, UpdateUrl, WifiSsid, FileRename, NewFolder, PokemonText, AiKey, AiModel, AiServer };
    void Start() {
        Settings::Get().Load();
        AiConfig::Get().Load();
        // The keys; their defaults follow the old "Phím âm lượng" settings.
        KeyMap::Get().Load(Settings::Get().Index(Setting::kKeyDirection) == 0, Settings::Get().Index(Setting::kKeyHold) == 0);
        if (KeyMap::Get().Haptic() > 0) MetalioVibe_SetIntensity(static_cast<uint8_t>(KeyMap::Get().Haptic()));
        KoSync::Get().Load();
        DeskService::Get().Load();
        // A firmware waiting to be accepted (just updated), or one that was not.
        pending_firmware_ = updater::PendingVerify();
        if (pending_firmware_) ESP_LOGW(TAG, "firmware %s on trial: accepted after 15 s running", updater::RunningVersion().c_str());
        rolled_back_from_ = updater::RolledBackVersion();
        // Building a .ttf font size takes seconds: say so.
        SdFonts::Get().SetBusyCallback([this](const std::string& m) { DrawBanner(m.c_str()); });
        Apply(Setting::kBlackDepth);
        Apply(Setting::kCleanEvery);
        Apply(Setting::kTextDarkness);
        Apply(Setting::kWakeKeys);
        // The frontlight as it was before the power went off.
        light_on_ = Settings::Get().LightWasOn();
        if (light_on_) ApplyLight();
        reader_.SetLayout(Settings::Get().Layout()); // the reader was built before the settings were read
        sd_ok_ = MountSd();
        if (sd_ok_) {
            stats_.Load();
            dict_.Scan();
            SdFonts::Get().Scan();
            reader_.SetLayout(Settings::Get().Layout()); // a reading font on the card needs the card
        }
        library_.Scan(sd_ok_);
        const std::string last = LoadLastBookPath();
        if (sd_ok_ && !last.empty() && OpenBook(last)) return;
        ShowLibrary();
    }

    /** Touches act when the finger goes down (the keyboard), from g_presses. */
    bool ActsOnPress() const { return mode_ == Mode::NoteEdit; }

    /** Apply one press; the screen is updated by FlushPresses after a batch. */
    void OnPress(int x, int y) {
        if (mode_ != Mode::NoteEdit) return;
        TouchTick();
        switch (note_editor_.ApplyTouch(x, y)) {
        case NoteEditor::Result::Save:
            if (typing_ != Typing::None) {
                FinishTyping(true);
                break;
            }
            if (!wifi_password_for_.empty()) {
                JoinNetwork(wifi_password_for_, note_editor_.Text());
                break;
            }
            if (searching_) {
                RunSearch(note_editor_.Text());
                break;
            }
            if (!highlights_.SetNote(note_begin_, note_editor_.Text())) ESP_LOGW(TAG, "note not saved");
            CloseNoteEditor();
            break;
        case NoteEditor::Result::Cancel:
            CloseNoteEditor();
            break;
        default:
            break;
        }
    }

    void FlushPresses() {
        if (mode_ == Mode::NoteEdit) note_editor_.Flush();
    }

    /** A long press means something here (selecting words in the reader). */
    bool WantsLongPress() const {
        if (mode_ == Mode::Library) return true; // hold a book: its sheet
        if (mode_ == Mode::Explore) return true; // hold an app: arrange the tab
        if (mode_ == Mode::Apps) return true;    // an app's row (its page); in an app, on_touch "long_press"
        return mode_ == Mode::Reader && !ai_sheet_open_ && highlights_.Enabled() && !reader_.Selecting() && !reader_.NoteOpen() &&
               !reader_.MenuOpen() && !edge_active_;
    }

    // `held_us`: how long the finger stayed; p.x/p.y is where it was let go.
    void OnTouchRelease(const metalio_touch_point_t& p, int64_t held_us) {
        const bool long_press = held_us >= kLongPressUs;
        if (EndEdgeDrag()) return; // the touch set the light
        const Gesture g = ClassifyGesture(p.start_x, p.start_y, p.x, p.y, held_us);
        if (g != Gesture::kTap) ESP_LOGI(TAG, "gesture %s", GestureName(g));
        // Pulled down from the top edge: the quick panel, on every screen but the keyboard and tests.
        if (g == Gesture::kPullDown && QuickAllowed()) {
            OpenQuick();
            return;
        }
        if (mode_ == Mode::Quick) {
            OnQuickTouch(p, g);
            return;
        }
        // The tab bar of the four tabs.
        if (OnTabScreen() && g == Gesture::kTap && !(mode_ == Mode::Settings && settings_.SheetOpen())) {
            const ui::Tab tab = ui::HitTab(p.start_x, p.start_y);
            if (tab != ui::Tab::kNone) {
                GoTab(tab);
                return;
            }
        }
        if (mode_ == Mode::Reader && reader_.Selecting()) {
            OnSelectionTouch(p);
            return;
        }
        if (mode_ == Mode::Reader && long_press && WantsLongPress()) {
            size_t begin = 0, end = 0;
            if (reader_.WordRangeAt(p.start_x, p.start_y, p.x, p.y, &begin, &end)) {
                reader_.ShowSelection(begin, end, highlights_.Overlaps(begin, end));
            }
            return;
        }
        switch (mode_) {
        case Mode::Library:
            OnLibraryTouch(p, g);
            break;
        case Mode::LibHold:
            OnHoldTouch(p, g);
            break;
        case Mode::Today:
            OnTodayTouch(p, g);
            break;
        case Mode::Explore:
            OnExploreTouch(p, g);
            break;
        case Mode::Quick: // handled above
            break;
        case Mode::Update:
            OnUpdateTouch(p, g);
            break;
        case Mode::Files:
            OnFilesTouch(p, g);
            break;
        case Mode::Pokemon:
            pokemon_app_.Touch(p.start_x, p.start_y, g);
            break;
        case Mode::Apps:
            apps_app_.Touch(p.start_x, p.start_y, g);
            break;
        case Mode::Game: // GbApp::Run reads the touch itself
            break;
        case Mode::Desk:
            if (desk_.Touch(p.start_x, p.start_y, g, DeskData()) == DeskView::Event::kExit) GoTab(tab_);
            break;
        case Mode::Settings:
            switch (settings_.Touch(p.start_x, p.start_y, g)) {
            case SettingsView::Event::kChanged:
                Apply(settings_.Changed());
                break;
            case SettingsView::Event::kWifi:
                OpenWifi();
                break;
            case SettingsView::Event::kSync:
                net_from_ = NetFrom::Settings;
                ko_status_.clear();
                ShowKosync();
                break;
            case SettingsView::Event::kOpds:
                net_from_ = NetFrom::Settings;
                ShowCatalogs();
                break;
            case SettingsView::Event::kClock:
                mode_ = Mode::Clock;
                clock_.Open();
                break;
            case SettingsView::Event::kHaptic:
                KeyTick();
                break;
            case SettingsView::Event::kUpdate:
                update_status_.clear();
                ShowUpdate();
                break;
            case SettingsView::Event::kTouchHaptic:
                TouchTick();
                break;
            case SettingsView::Event::kDeskOpen:
                ShowDesk();
                break;
            case SettingsView::Event::kOffPreview:
                PreviewOffScreen();
                break;
            case SettingsView::Event::kDeskCity:
                StartTyping(Typing::DeskCity, "Vị trí thời tiết", "Tên thành phố, ví dụ Hà Nội (để trống: đoán theo mạng)",
                            DeskService::Get().City(), "Lưu ›", true);
                break;
            case SettingsView::Event::kDeskAgent:
                StartTyping(Typing::DeskAgent, "Máy tính (desk-agent)", "Địa chỉ máy tính, ví dụ 192.168.1.20",
                            DeskService::Get().Agent(), "Lưu ›", true);
                break;
            case SettingsView::Event::kAi:
                ai_settings_.SetStatus("");
                ShowAiSettings();
                break;
            case SettingsView::Event::kNone:
                break;
            }
            break;
        case Mode::Usb:
            if (usb_.HitDone(p.start_x, p.start_y)) StopUsb();
            break;
        case Mode::Wifi:
            OnWifiTouch(p, g);
            break;
        case Mode::Transfer:
            OnTransferTouch(p, g);
            break;
        case Mode::AiSettings:
            OnAiSettingsTouch(p, g);
            break;
        case Mode::AiPaste:
            OnAiPasteTouch(p, g);
            break;
        case Mode::Kosync:
            OnKosyncTouch(p);
            break;
        case Mode::SyncChoice:
            OnSyncChoiceTouch(p);
            break;
        case Mode::Opds:
            OnOpdsTouch(p);
            break;
        case Mode::OpdsBook:
            OnOpdsBookTouch(p);
            break;
        case Mode::Stats:
            if (stats_view_.HitBack(p.start_x, p.start_y) || g == Gesture::kEdgeBack) {
                GoTab(tab_);
            } else if (stats_view_.HitGoal(p.start_x, p.start_y)) {
                Settings::Get().Cycle(Setting::kDailyGoal);
                stats_view_.Show(stats_);
            }
            break;
        case Mode::Clock:
            switch (clock_.Touch(p.start_x, p.start_y)) {
            case ClockView::Result::Save:
                if (!MetalioRtc_SetSystemTime(clock_.Epoch())) ESP_LOGW(TAG, "clock set, RTC chip not written");
                ESP_LOGI(TAG, "clock set by hand: epoch %lld", static_cast<long long>(clock_.Epoch()));
                ShowSettings();
                break;
            case ClockView::Result::Cancel:
                ShowSettings();
                break;
            case ClockView::Result::None:
                break;
            }
            break;
        case Mode::Reader:
            OnReaderTouch(p);
            break;
        case Mode::Toc:
            if (const TocEntry* e = toc_.Hit(p.start_x, p.start_y)) {
                mode_ = Mode::Reader;
                if (toc_list_ == TocList::Search) reader_.JumpToParagraphOf(e->offset);
                else reader_.JumpTo(e->offset);
            } else if (toc_.HitLink(p.start_x, p.start_y)) {
                if (toc_list_ == TocList::Search) { // "Tìm lại"
                    OpenSearch();
                } else if (toc_bookmarks_) { // from the bookmarks to the contents
                    OpenToc(false);
                } else {
                    mode_ = Mode::Highlights;
                    highlights_view_.Open(&highlights_, &book_, reader_.Position());
                }
            } else if (toc_.HitBack(p.start_x, p.start_y)) {
                mode_ = Mode::Reader;
                reader_.Show(METALIO_REFRESH_FULL);
            }
            break;
        case Mode::NoteEdit: // handled on press (OnTouchPress)
            break;
        case Mode::Highlights:
            if (const Highlight* h = highlights_view_.Hit(p.start_x, p.start_y)) {
                mode_ = Mode::Reader;
                reader_.JumpTo(h->begin);
            } else if (highlights_view_.HitBack(p.start_x, p.start_y)) {
                mode_ = Mode::Toc;
                toc_.Show();
            }
            break;
        }
    }

    // ---- Wi-Fi (Settings › Wi-Fi): networks, transferring files, the clock ----
    static constexpr const char* kTransferTitle = "Truyền tệp qua Wi-Fi";
    std::string WifiStatus() const {
        Wifi& w = Wifi::Get();
        std::string st;
        if (w.Connected()) st = "Đã nối: " + w.SavedSsid() + " · " + w.Ip();
        else st = w.SavedSsids().empty() ? "Chạm một mạng để nối" : std::to_string(w.SavedSsids().size()) + " mạng đã lưu";
        if (net_after_) st = "Chọn mạng cho: " + net_purpose_ + ". " + st;
        return st;
    }

    void OpenWifi() {
        WaitDeskFetch();
        mode_ = Mode::Wifi;
        wifi_sheet_open_ = false;
        wifi_view_.ShowBusy("Đang tìm mạng Wi-Fi…");
        networks_ = Wifi::Get().Scan();
        ShowWifiList();
    }

    void ShowWifiList(const std::string& status = {}) {
        mode_ = Mode::Wifi;
        wifi_sheet_open_ = false;
        std::string st = status.empty() ? WifiStatus() : status;
        if (!status.empty() && net_after_) st = "Chọn mạng cho: " + net_purpose_ + " (" + status + ")";
        // Transferring files can also go over the device's own Wi-Fi.
        wifi_view_.ShowList(networks_, st, net_after_ && net_purpose_ == kTransferTitle);
    }

    // Joined a network: sending books goes on if that is what it was for.
    void Joined() {
        if (!MetalioRtc_TimeValid()) Wifi::Get().SyncTime(); // the clock, while we are online
        UpdateStatusLine();
        if (net_after_) { // the task that was waiting for a network
            std::function<void()> next = std::move(net_after_);
            net_after_ = nullptr;
            net_cancel_ = nullptr;
            next();
        } else {
            ShowWifiList();
        }
    }

    void JoinNetwork(std::string ssid, const std::string& pass) { // ssid by value: callers pass wifi_password_for_, cleared below
        wifi_password_for_.clear();
        mode_ = Mode::Wifi;
        wifi_view_.ShowBusy(("Đang nối " + ssid + "…").c_str());
        if (Wifi::Get().Connect(ssid, pass)) Joined();
        else ShowWifiList(ssid + ": " + Wifi::Get().LastError());
    }

    // A saved network: its saved password; a wrong one asks for the new one.
    void JoinKnown(const std::string& ssid) {
        Wifi& w = Wifi::Get();
        mode_ = Mode::Wifi;
        wifi_view_.ShowBusy(("Đang nối " + ssid + "…").c_str());
        if (w.ConnectKnown(ssid)) {
            Joined();
        } else if (w.LastError().find("mật khẩu") != std::string::npos) {
            AskWifiPassword(ssid);
        } else {
            ShowWifiList(ssid + ": " + w.LastError());
        }
    }

    void AskWifiPassword(const std::string& ssid) {
        wifi_password_for_ = ssid;
        mode_ = Mode::NoteEdit;
        password_title_ = "Mật khẩu Wi-Fi";
        note_editor_.Open("Mạng: " + ssid + " (mạng mở: để trống)", "", password_title_.c_str(), "Nối ›", true, true);
        g_presses.Clear();
    }

    void SetClockFromNetwork() {
        if (!EnsureOnline("Lấy giờ từ mạng", [this] { SetClockFromNetwork(); }, [this] { ShowWifiList(); })) return;
        wifi_view_.ShowBusy("Đang lấy giờ từ mạng…");
        const bool ok = Wifi::Get().SyncTime();
        ShowWifiList(ok ? "Đã đặt giờ theo mạng." : "Không lấy được giờ từ mạng.");
    }

    // Out of the Wi-Fi screen: back to where it was opened (sending books: Khám phá).
    void LeaveWifi() {
        StopWifi();
        UpdateStatusLine();
        net_after_ = nullptr;
        if (net_cancel_) { // back to the task's screen, the task given up
            std::function<void()> back = std::move(net_cancel_);
            net_cancel_ = nullptr;
            back();
        } else {
            ShowSettings();
        }
    }

    void OnWifiTouch(const metalio_touch_point_t& p, Gesture g) {
        Wifi& w = Wifi::Get();
        if (wifi_sheet_open_) {
            const std::string ssid = wifi_view_.SheetNetwork();
            switch (wifi_view_.HitSheet(p.start_x, p.start_y)) {
            case WifiView::SheetAction::kClose:
                ShowWifiList();
                break;
            case WifiView::SheetAction::kJoin:
                wifi_sheet_open_ = false;
                JoinKnown(ssid);
                break;
            case WifiView::SheetAction::kForget:
                if (w.Connected() && w.SavedSsid() == ssid) w.Stop();
                w.Forget(ssid);
                ShowWifiList("Đã quên " + ssid + ".");
                break;
            case WifiView::SheetAction::kNone:
                break;
            }
            return;
        }
        if (wifi_view_.HitBack(p.start_x, p.start_y) || g == Gesture::kEdgeBack) {
            LeaveWifi();
        } else if (g == Gesture::kLongPress) {
            const Wifi::Network* n = wifi_view_.HitNetwork(p.start_x, p.start_y);
            if (n != nullptr && w.IsSaved(n->ssid)) {
                wifi_sheet_open_ = true;
                wifi_view_.ShowSheet(n->ssid);
            }
        } else if (g != Gesture::kTap) {
            return;
        } else if (wifi_view_.HitSend(p.start_x, p.start_y)) {
            StartTransfer();
        } else if (wifi_view_.HitClock(p.start_x, p.start_y)) {
            SetClockFromNetwork();
        } else if (wifi_view_.HitRescan(p.start_x, p.start_y)) {
            OpenWifi();
        } else if (wifi_view_.HitHotspot(p.start_x, p.start_y)) {
            StartHotspotTransfer();
        } else if (wifi_view_.HitOther(p.start_x, p.start_y)) {
            StartTyping(Typing::WifiSsid, "Mạng Wi-Fi khác", "Tên mạng (SSID), đúng chữ hoa chữ thường", "", "Tiếp ›", true);
        } else if (const Wifi::Network* n = wifi_view_.HitNetwork(p.start_x, p.start_y)) {
            const std::string ssid = n->ssid;
            if (w.Connected() && w.SavedSsid() == ssid) {
                ShowWifiList("Đang nối " + ssid + " rồi.");
            } else if (w.IsSaved(ssid)) {
                JoinKnown(ssid);
            } else if (!n->secure) {
                JoinNetwork(ssid, "");
            } else {
                AskWifiPassword(ssid);
            }
        }
    }

    // Sending books: a saved network in reach is joined by itself; none
    // joined, the network list comes up to pick or type one, and sending
    // starts once joined. "Đổi mạng" goes back to that list.
    void StartTransfer() {
        Wifi& w = Wifi::Get();
        if (!EnsureOnline(kTransferTitle, [this] { StartTransfer(); }, [this] { GoTab(tab_); })) return;
        UpdateStatusLine();
        if (!server_.Start()) {
            ShowWifiList("Không mở được máy chủ truyền tệp.");
            return;
        }
        mode_ = Mode::Transfer;
        transfer_url_ = "http://" + w.Ip();
        shown_received_ = 0;
        server_.SetProtected(book_.Path());
        ShowTransferScreen();
    }

    // No network about: the device's own Wi-Fi, the phone joins it.
    void StartHotspotTransfer() {
        net_after_ = nullptr;
        net_cancel_ = nullptr;
        Wifi& w = Wifi::Get();
        wifi_view_.ShowBusy("Đang phát Wi-Fi của máy…");
        if (!w.StartHotspot() || !server_.Start()) {
            ShowWifiList("Không phát được Wi-Fi của máy.");
            return;
        }
        mode_ = Mode::Transfer;
        transfer_url_ = std::string("http://") + Wifi::kHotspotIp;
        shown_received_ = 0;
        server_.SetProtected(book_.Path());
        UpdateStatusLine();
        ShowTransferScreen();
    }

    void ShowTransferScreen() {
        Wifi& w = Wifi::Get();
        if (w.HotspotOn()) {
            wifi_view_.ShowTransfer(w.HotspotSsid(), transfer_url_, server_.Received(), server_.Bytes(), w.HotspotPassword());
        } else {
            wifi_view_.ShowTransfer(w.SavedSsid(), transfer_url_, server_.Received(), server_.Bytes());
        }
    }

    void OnTransferTouch(const metalio_touch_point_t& p, Gesture g) {
        if (g != Gesture::kTap && g != Gesture::kEdgeBack) return;
        if (g == Gesture::kEdgeBack || wifi_view_.HitDone(p.start_x, p.start_y) || wifi_view_.HitBack(p.start_x, p.start_y)) {
            StopTransfer();
        } else if (wifi_view_.HitChangeNetwork(p.start_x, p.start_y)) {
            server_.Stop();
            net_after_ = [this] { StartTransfer(); };
            net_cancel_ = [this] { StopTransfer(); };
            net_purpose_ = kTransferTitle;
            OpenWifi();
        }
    }

    void StopTransfer() {
        EndTransfer();
        ShowLibrary();
    }

    void EndTransfer() {
        server_.Stop();
        Wifi::Get().Stop();
        UpdateStatusLine();
        // New books, fonts or dictionaries may have arrived.
        library_.Scan(sd_ok_);
        SdFonts::Get().Scan();
        dict_.Scan();
    }

    // While books arrive: keep awake, show each one.
    void PollTransfer() {
        if (mode_ != Mode::Transfer || !server_.Running()) return;
        NoteActivity();
        const std::vector<std::string> got = server_.Received();
        if (got.size() != shown_received_) {
            shown_received_ = got.size();
            ShowTransferScreen();
        }
    }


    // ---- Typing a network setting (the keyboard in plain mode) ----
    void StartTyping(Typing what, const char* title, const std::string& hint, const std::string& text,
                     const char* save, bool plain) {
        typing_ = what;
        typing_title_ = title;
        mode_ = Mode::NoteEdit;
        note_editor_.Open(hint, text, typing_title_.c_str(), save, true, plain);
        g_presses.Clear();
    }

    void FinishTyping(bool save) {
        const Typing what = typing_;
        typing_ = Typing::None;
        std::string text = note_editor_.Text();
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
        while (!text.empty() && (text.front() == ' ' || text.front() == '\n')) text.erase(0, 1);
        KoSync& ks = KoSync::Get();
        switch (what) {
        case Typing::KoServer:
            if (save) ks.SetServer(text);
            ShowKosync();
            break;
        case Typing::KoUser:
            if (save) ks.SetUser(text);
            ShowKosync();
            break;
        case Typing::KoPass:
            if (save) ks.SetPassword(note_editor_.Text()); // as typed: spaces count
            ShowKosync();
            break;
        case Typing::OpdsUrl:
            if (save && !text.empty()) AddCatalog(text);
            else ShowCatalogs();
            break;
        case Typing::OpdsSearch:
            if (save && !text.empty()) SearchFeed(text);
            else ShowFeed();
            break;
        case Typing::LibrarySearch:
            if (save) library_.SetQuery(text);
            ShowLibrary();
            break;
        case Typing::DeskCity:
            if (save) DeskService::Get().SetCity(text);
            ShowSettings();
            break;
        case Typing::DeskAgent:
            if (save) DeskService::Get().SetAgent(text);
            ShowSettings();
            break;
        case Typing::UpdateUrl:
            if (save) updater::SetUrl(text);
            ShowUpdate();
            break;
        case Typing::WifiSsid:
            if (save && !text.empty()) AskWifiPassword(text); // then its password (empty: an open network)
            else ShowWifiList();
            break;
        case Typing::FileRename:
            mode_ = Mode::Files;
            if (save && !text.empty()) files_.Rename(text);
            else files_.Show();
            break;
        case Typing::NewFolder:
            mode_ = Mode::Files;
            if (save && !text.empty()) files_.MakeFolder(text);
            else files_.Show();
            break;
        case Typing::AiKey:
            if (save && !text.empty()) {
                AiConfig& ai = AiConfig::Get();
                const bool ok = ai.SetKey(ai_typing_vendor_, text);
                ai_settings_.SetStatus(ok ? "Đã lưu key " + std::string(AiVendorName(ai_typing_vendor_)) + " " +
                                                ai.KeyTail(ai_typing_vendor_)
                                          : std::string("Key không hợp lệ (quá ngắn hoặc có dấu cách)"));
            }
            ShowAiSettings();
            break;
        case Typing::AiModel:
            if (save) AiConfig::Get().SetModel(ai_typing_vendor_, text);
            ShowAiSettings();
            break;
        case Typing::AiServer:
            if (save) AiConfig::Get().SetXiaozhiServer(text);
            ShowAiSettings();
            break;
        case Typing::PokemonText: {
            auto done = std::move(pk_typing_done_);
            pk_typing_done_ = nullptr;
            mode_ = Mode::Pokemon;
            if (done) done(save, text);
            break;
        }
        case Typing::None:
            break;
        }
        UpdateSyncButton();
    }

    // Wi-Fi for a feature asked for by hand (KOSync, OPDS, the clock, an
    // update, sending books): already joined, or a saved network in reach
    // joined now; else the network list comes up to pick or type one, and
    // `retry` runs once joined (`cancel` if the list is left). True when
    // online now; false: the list is on screen, the caller just returns.
    bool EnsureOnline(const std::string& title, std::function<void()> retry, std::function<void()> cancel) {
        WaitDeskFetch();
        Wifi& w = Wifi::Get();
        if (w.Connected()) return true;
        panel_.ShowBusy(title, "Đang nối mạng Wi-Fi đã lưu…");
        if (w.ConnectSaved()) {
            if (!MetalioRtc_TimeValid()) w.SyncTime();
            UpdateStatusLine();
            return true;
        }
        net_after_ = std::move(retry);
        net_cancel_ = std::move(cancel);
        net_purpose_ = title;
        const std::string why = w.LastError();
        mode_ = Mode::Wifi;
        wifi_view_.ShowBusy("Đang tìm mạng Wi-Fi…");
        networks_ = w.Scan();
        ShowWifiList(why);
        return false;
    }

    // ---- KOReader sync ----
    void UpdateSyncButton() { reader_.SetSyncEnabled(KoSync::Get().Configured() && !book_.Spine().empty()); }

    void ShowKosync() {
        mode_ = Mode::Kosync;
        const KoSync& ks = KoSync::Get();
        panel_.Show("Đồng bộ KOReader", ko_status_,
                    {{"Máy chủ", ks.Server()},
                     {"Tên đăng nhập", ks.User().empty() ? std::string("(chạm để nhập)") : ks.User()},
                     {"Mật khẩu", ks.HasPassword() ? std::string("••••••••") : std::string("(chạm để nhập)")},
                     {"Nhận diện sách", ks.MatchByName() ? "Theo tên tệp" : "Theo nội dung tệp (binary)"},
                     {"Khi vị trí khác nhau", ks.Smart() ? "Lấy chỗ đọc xa hơn" : "Hỏi mỗi lần"},
                     {"Tự đồng bộ", ks.Auto() ? "Khi mở sách, rời sách và khi nghỉ" : "Tắt (bấm nút trong menu)"}},
                    "Dùng cùng máy chủ, tài khoản và cách nhận diện sách với KOReader, CrossPoint. Khi đọc: menu › "
                    "nút hai mũi tên cạnh kính lúp.",
                    {"Đăng nhập", "Tạo tài khoản"});
    }

    void OnKosyncTouch(const metalio_touch_point_t& p) {
        KoSync& ks = KoSync::Get();
        if (panel_.HitBack(p.start_x, p.start_y)) {
            LeaveNetScreen();
            return;
        }
        switch (panel_.HitRow(p.start_x, p.start_y)) {
        case 0:
            StartTyping(Typing::KoServer, "Máy chủ KOSync", "Để trống: máy chủ của CrossPoint", ks.Server(), "Lưu ›", true);
            return;
        case 1:
            StartTyping(Typing::KoUser, "Tên đăng nhập", "Tên tài khoản KOSync", ks.User(), "Lưu ›", true);
            return;
        case 2:
            StartTyping(Typing::KoPass, "Mật khẩu KOSync", "Mật khẩu (chỉ lưu dạng mã MD5)", "", "Lưu ›", true);
            return;
        case 3:
            ks.ToggleMatchByName();
            ko_doc_path_.clear(); // the id changes
            ShowKosync();
            return;
        case 4:
            ks.ToggleSmart();
            ShowKosync();
            return;
        case 5:
            ks.ToggleAuto();
            ShowKosync();
            return;
        default:
            break;
        }
        const int button = panel_.HitButton(p.start_x, p.start_y);
        if (button >= 0) KosyncAccount(button);
    }

    // "Đăng nhập" (0) or "Tạo tài khoản" (1).
    void KosyncAccount(int button) {
        KoSync& ks = KoSync::Get();
        if (!ks.Configured()) {
            ko_status_ = "Nhập tên đăng nhập và mật khẩu trước.";
        } else if (!EnsureOnline("Đồng bộ KOReader", [this, button] { KosyncAccount(button); }, [this] { ShowKosync(); })) {
            return;
        } else {
            panel_.ShowBusy("Đồng bộ KOReader", button == 0 ? "Đang đăng nhập…" : "Đang tạo tài khoản…");
            const KoSync::Result r = button == 0 ? ks.Login() : ks.Register();
            ko_status_ = r == KoSync::Result::Ok ? (button == 0 ? "Đã đăng nhập." : "Đã tạo tài khoản, đã đăng nhập.")
                                                 : KoSync::Describe(r);
        }
        ShowKosync();
        DrawBanner(ko_status_.c_str()); // the result, hard to miss (the status line is small)
    }

    // Chapter (TOC entry) holding a text offset, or the book's title.
    std::string ChapterAt(size_t offset) const {
        const TocEntry* found = nullptr;
        for (const TocEntry& e : book_.Toc()) {
            if (e.offset <= offset && (found == nullptr || e.offset >= found->offset)) found = &e;
        }
        return found ? found->label : book_.Title();
    }

    static std::string Percent(double v) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%.1f%%", v * 100);
        for (char* c = buf; *c; ++c) {
            if (*c == '.') *c = ','; // Vietnamese decimal comma
        }
        return buf;
    }

    double HerePercent() const {
        return book_.Size() ? static_cast<double>(reader_.Position()) / static_cast<double>(book_.Size()) : 0;
    }

    // The reader menu's sync button: the server's place for this book; if
    // another reader left it elsewhere, ask which one wins, else send ours.
    void SyncBook(bool by_hand = true) {
        if (by_hand) {
            auto back = [this] {
                mode_ = Mode::Reader;
                reader_.Show(METALIO_REFRESH_GRAY);
            };
            if (!EnsureOnline("Đồng bộ vị trí", [this] { SyncBook(); }, back)) return;
        } else {
            Wifi& w = Wifi::Get();
            WaitDeskFetch();
            if (!w.Connected()) panel_.ShowBusy("Đồng bộ vị trí", "Đang nối mạng Wi-Fi đã lưu…");
            if (!w.Connected() && !w.ConnectSaved()) {
                LeaveSync("Chưa nối được mạng Wi-Fi đã lưu.");
                return;
            }
        }
        panel_.ShowBusy("Đồng bộ vị trí", "Đang hỏi máy chủ…");
        UpdateDocId();
        KoSync& ks = KoSync::Get();
        KoSync::Remote remote;
        const KoSync::Result r = ks.Pull(ko_doc_id_, &remote);
        if (r != KoSync::Result::Ok && r != KoSync::Result::NotFound) {
            LeaveSync(KoSync::Describe(r));
            return;
        }
        const size_t here = reader_.Position();
        if (r == KoSync::Result::Ok && remote.progress != KoXPointer(book_, here)) {
            bool exact = false;
            sync_remote_ = KoOffsetOf(book_, remote.progress, remote.percentage, &exact);
            sync_exact_ = exact;
            ESP_LOGI(TAG, "sync: server %s (%.4f) -> %u%s, here %u", remote.progress.c_str(), remote.percentage,
                     static_cast<unsigned>(sync_remote_), exact ? "" : " (approximate)", static_cast<unsigned>(here));
            if (ks.Smart()) { // the place further in the book wins
                if (sync_remote_ > here) {
                    Wifi::Get().Stop();
                    mode_ = Mode::Reader;
                    JumpToRemote();
                    DrawBanner(("Đến chỗ của " + (remote.device.empty() ? std::string("máy kia") : remote.device) +
                                " (" + Percent(remote.percentage) + ").")
                                   .c_str());
                } else {
                    PushHere();
                }
                return;
            }
            std::string who = remote.device.empty() ? std::string("Máy kia") : "Máy kia (" + remote.device + ")";
            if (remote.device_id == ks.DeviceId()) who = "Máy này, lần trước";
            if (remote.timestamp > 0) {
                const time_t t = static_cast<time_t>(remote.timestamp);
                struct tm tm = {};
                localtime_r(&t, &tm);
                char when[24];
                strftime(when, sizeof(when), " · %d/%m %H:%M", &tm);
                who += when;
            }
            mode_ = Mode::SyncChoice;
            panel_.Show("Đồng bộ vị trí", "Máy chủ giữ một chỗ khác trong sách này.",
                        {{who, Percent(remote.percentage) + " · " + ChapterAt(sync_remote_)},
                         {"Đang đọc ở đây", Percent(HerePercent()) + " · " + ChapterAt(here)}},
                        "", {"Đến chỗ đó", "Gửi chỗ này"});
            return;
        }
        PushHere();
    }

    void UpdateDocId() {
        const std::string key = book_.Path() + (KoSync::Get().MatchByName() ? "#name" : "#bin");
        if (ko_doc_path_ == key) return;
        ko_doc_id_ = KoSync::Get().DocumentId(book_.Path());
        ko_doc_path_ = key;
    }

    bool AutoSyncOn() const {
        return KoSync::Get().Auto() && KoSync::Get().Configured() && !book_.Spine().empty() &&
               !Wifi::Get().SavedSsid().empty();
    }

    // Automatic sync: the place goes to the server without asking (leaving a
    // book, standby). Wi-Fi is joined for it and stopped after.
    void PushQuietly() {
        if (!AutoSyncOn()) return;
        WaitDeskFetch(); // a Desk fetch started before the book may still be using Wi-Fi
        Wifi& w = Wifi::Get();
        if (!w.Connected() && !w.ConnectSaved()) {
            w.Stop(); // a failed join leaves the radio on
            return;
        }
        UpdateDocId();
        const KoSync::Result r = KoSync::Get().Push(ko_doc_id_, KoXPointer(book_, reader_.Position()), HerePercent());
        ESP_LOGI(TAG, "auto sync on leaving: %s", KoSync::Describe(r));
        w.Stop();
    }

    void PushHere() {
        panel_.ShowBusy("Đồng bộ vị trí", "Đang gửi vị trí…");
        const KoSync::Result r = KoSync::Get().Push(ko_doc_id_, KoXPointer(book_, reader_.Position()), HerePercent());
        LeaveSync(r == KoSync::Result::Ok ? ("Đã gửi vị trí " + Percent(HerePercent()) + " lên máy chủ.").c_str()
                                          : KoSync::Describe(r));
    }

    // The server's place: exact (an xpointer) as is, from a percentage at its
    // paragraph's start (not mid-word).
    void JumpToRemote() {
        if (sync_exact_) reader_.JumpTo(sync_remote_);
        else reader_.JumpToParagraphOf(sync_remote_);
    }

    // Back to the page (Wi-Fi off), with a message in a band if any.
    void LeaveSync(const char* message = nullptr) {
        Wifi::Get().Stop();
        mode_ = Mode::Reader;
        reader_.Show(METALIO_REFRESH_FULL);
        if (message != nullptr) DrawBanner(message);
    }

    void OnSyncChoiceTouch(const metalio_touch_point_t& p) {
        if (panel_.HitBack(p.start_x, p.start_y)) {
            LeaveSync();
            return;
        }
        switch (panel_.HitButton(p.start_x, p.start_y)) {
        case 0: // the server's place
            Wifi::Get().Stop();
            mode_ = Mode::Reader;
            JumpToRemote();
            break;
        case 1:
            PushHere();
            break;
        default:
            break;
        }
    }

    // ---- Online libraries (OPDS) ----
    static std::string CatalogsPath() { return std::string(METALIO_SD_MOUNT) + "/opds.txt"; }

    void LoadCatalogs() {
        std::string text;
        if (FILE* f = OpenSafely(CatalogsPath())) {
            char buf[1024];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 64 * 1024) text.append(buf, n);
            fclose(f);
            catalogs_ = ParseCatalogs(text);
        } else {
            catalogs_ = DefaultCatalogs();
            SaveCatalogs();
        }
    }

    void SaveCatalogs() {
        if (FILE* f = CreateSafely(CatalogsPath(), "wb")) {
            const std::string text = FormatCatalogs(catalogs_);
            const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
            CommitFile(f, CatalogsPath(), ok);
        }
    }

    void AddCatalog(const std::string& url) {
        const std::vector<OpdsCatalog> added = ParseCatalogs(url.find("://") == std::string::npos ? "http://" + url : url);
        LoadCatalogs();
        if (!added.empty()) {
            catalogs_.push_back(added[0]);
            SaveCatalogs();
        }
        ShowCatalogs();
    }

    void ShowCatalogs() {
        mode_ = Mode::Opds;
        catalog_ = -1;
        feeds_.clear();
        LoadCatalogs();
        opds_rows_.clear();
        for (size_t i = 0; i < catalogs_.size(); ++i) opds_rows_.push_back({i + 1, 0, catalogs_[i].name});
        opds_rows_.push_back({catalogs_.size() + 1, 0, "+ Thêm địa chỉ OPDS…"});
        opds_title_ = "‹ Thư viện mạng";
        opds_link_.clear();
        opds_list_.Open(&opds_rows_, 0, opds_title_.c_str(), opds_link_.c_str(), "");
    }

    HttpHeaders CatalogHeaders() const {
        HttpHeaders h = {{"Accept", "application/atom+xml, application/xml;q=0.9, */*;q=0.5"}};
        if (catalog_ >= 0 && static_cast<size_t>(catalog_) < catalogs_.size()) {
            const OpdsCatalog& c = catalogs_[static_cast<size_t>(catalog_)];
            if (!c.user.empty()) h.push_back({"Authorization", "Basic " + Base64(c.user + ":" + c.password)});
        }
        return h;
    }

    // Fetch a feed and show it on top of the opened ones; on failure the
    // screen before stays, with the reason in a band.
    void OpenFeed(const std::string& url) {
        const std::string title = catalogs_[static_cast<size_t>(catalog_)].name;
        std::string error;
        auto back = [this] {
            if (feeds_.empty()) ShowCatalogs();
            else ShowFeed();
        };
        if (!EnsureOnline(title, [this, url] { OpenFeed(url); }, back)) {
            return;
        } else {
            panel_.ShowBusy(title, "Đang tải danh mục…");
            const HttpResponse r = HttpRequest("GET", url, CatalogHeaders(), {}, 1024 * 1024);
            OpdsFeed feed;
            if (r.status == 0) {
                error = "Không nối được thư viện.";
            } else if (r.status == 401) {
                error = "Thư viện cần đăng nhập (sửa opds.txt).";
            } else if (!r.Ok()) {
                error = "Thư viện báo lỗi " + std::to_string(r.status) + ".";
            } else if (!ParseOpds(r.body, r.url.empty() ? url : r.url, &feed)) {
                error = "Không phải danh mục OPDS (máy chủ đang bảo trì?).";
            } else {
                if (feed.title.empty()) feed.title = title;
                feeds_.push_back(std::move(feed));
                ShowFeed();
                return;
            }
        }
        if (feeds_.empty()) ShowCatalogs();
        else ShowFeed();
        DrawBanner(error.c_str());
    }

    void ShowFeed() {
        if (feeds_.empty()) {
            ShowCatalogs();
            return;
        }
        mode_ = Mode::Opds;
        const OpdsFeed& feed = feeds_.back();
        opds_rows_.clear();
        for (size_t i = 0; i < feed.entries.size(); ++i) {
            const OpdsEntry& e = feed.entries[i];
            std::string label = e.title;
            // Gutenberg puts the author in the content of a list entry.
            const std::string& by = !e.author.empty() ? e.author : e.summary;
            if (!by.empty() && by.size() < 60 && by.find('\n') == std::string::npos) label += " · " + by;
            opds_rows_.push_back({i + 1, 0, label});
        }
        if (!feed.next.empty()) opds_rows_.push_back({feed.entries.size() + 1, 0, "Xem tiếp ›"});
        opds_link_ = feed.search.empty() ? "" : "Tìm ›";
        // The title must leave room for "Tìm ›" on the right of the header.
        opds_title_ = EllipsizeLine(ui_, "‹ " + feed.title, METALIO_LOGICAL_W - 80 - (opds_link_.empty() ? 0 : 120));
        opds_list_.Open(&opds_rows_, 0, opds_title_.c_str(), opds_link_.c_str(), "Danh mục trống.");
    }

    // Back from the KOSync or OPDS screens: the settings (Wi-Fi off) or the Wi-Fi list.
    void LeaveNetScreen() {
        switch (net_from_) {
        case NetFrom::Settings:
            StopWifi();
            ShowSettings();
            break;
        case NetFrom::Explore:
            StopWifi();
            ShowExplore();
            break;
        case NetFrom::Wifi:
            ShowWifiList();
            break;
        }
    }

    void OpdsBack() {
        if (catalog_ < 0) {
            LeaveNetScreen();
            return;
        }
        if (!feeds_.empty()) feeds_.pop_back();
        if (feeds_.empty()) ShowCatalogs();
        else ShowFeed();
    }

    void SearchFeed(const std::string& words) {
        OpdsFeed& feed = feeds_.back();
        if (!feed.search_is_template) { // an OpenSearch description: its template first
            if (!EnsureOnline(feed.title, [this, words] { SearchFeed(words); }, [this] { ShowFeed(); })) return;
            panel_.ShowBusy(feed.title, "Đang tìm…");
            const HttpResponse r = HttpRequest("GET", feed.search, CatalogHeaders(), {}, 64 * 1024);
            const std::string tmpl = r.Ok() ? OpenSearchTemplate(r.body, r.url.empty() ? feed.search : r.url) : "";
            if (tmpl.empty()) {
                ShowFeed();
                DrawBanner("Thư viện này không tìm được.");
                return;
            }
            feed.search = tmpl;
            feed.search_is_template = true;
        }
        OpenFeed(FillSearch(feed.search, words));
    }

    void OnOpdsTouch(const metalio_touch_point_t& p) {
        if (const TocEntry* e = opds_list_.Hit(p.start_x, p.start_y)) {
            const size_t i = e->offset - 1;
            if (catalog_ < 0) {
                if (i < catalogs_.size()) {
                    catalog_ = static_cast<int>(i);
                    feeds_.clear();
                    OpenFeed(catalogs_[i].url);
                } else {
                    StartTyping(Typing::OpdsUrl, "Thêm thư viện", "Địa chỉ OPDS, ví dụ http://192.168.1.10:8080/opds",
                                "", "Thêm ›", true);
                }
                return;
            }
            const OpdsFeed& feed = feeds_.back();
            if (i >= feed.entries.size()) {
                OpenFeed(feed.next);
            } else if (!feed.entries[i].download.empty()) {
                opds_book_ = i;
                opds_status_.clear();
                ShowOpdsBook();
            } else {
                OpenFeed(feed.entries[i].nav);
            }
        } else if (opds_list_.HitLink(p.start_x, p.start_y) && !opds_link_.empty()) {
            StartTyping(Typing::OpdsSearch, "Tìm trong thư viện", "Tên sách hoặc tác giả", "", "Tìm ›", false);
        } else if (opds_list_.HitBack(p.start_x, p.start_y)) {
            OpdsBack();
        }
    }

    // Where a book of the feed goes on the card: books/<title - author>.epub
    std::string OpdsBookPath(const OpdsEntry& e) const {
        const std::string name = e.author.empty() ? e.title : e.title + " - " + e.author;
        return std::string(METALIO_SD_MOUNT) + "/books/" + SafeFileName(name) + (e.format == "TXT" ? ".txt" : ".epub");
    }

    void ShowOpdsBook() {
        mode_ = Mode::OpdsBook;
        const OpdsEntry& e = feeds_.back().entries[opds_book_];
        const std::string path = OpdsBookPath(e);
        struct stat st = {};
        const bool have = stat(path.c_str(), &st) == 0 && st.st_size > 0;
        std::vector<std::string> buttons = {"Tải về"};
        if (have) buttons = {"Đọc ngay", "Tải lại"};
        panel_.Show(e.title, opds_status_.empty() && have ? "Đã có trên thẻ nhớ." : opds_status_,
                    {{"Tác giả", e.author.empty() ? std::string("—") : e.author}, {"Định dạng", e.format}}, e.summary,
                    buttons);
    }

    void OnOpdsBookTouch(const metalio_touch_point_t& p) {
        if (panel_.HitBack(p.start_x, p.start_y)) {
            ShowFeed();
            return;
        }
        const int button = panel_.HitButton(p.start_x, p.start_y);
        if (button >= 0) OpdsBookAction(button);
    }

    void OpdsBookAction(int button) {
        const OpdsEntry e = feeds_.back().entries[opds_book_];
        const std::string path = OpdsBookPath(e);
        struct stat st = {};
        const bool have = stat(path.c_str(), &st) == 0 && st.st_size > 0;
        if (have && button == 0) { // read it
            Wifi::Get().Stop();
            library_.Scan(sd_ok_);
            if (!OpenBook(path)) ShowLibrary();
            return;
        }
        if (!EnsureOnline(e.title, [this, button] { OpdsBookAction(button); }, [this] { ShowOpdsBook(); })) return;
        mkdir((std::string(METALIO_SD_MOUNT) + "/books").c_str(), 0775);
        panel_.ShowBusy(e.title, "Đang tải về…");
        int shown = -1;
        std::string error;
        const bool ok = HttpDownload(
            e.download, CatalogHeaders(), path,
            [&](size_t done, size_t total) {
                NoteActivity(); // a long download is not idle time
                const int step = total > 0 ? static_cast<int>(done * 10 / total) : static_cast<int>(done / (512 * 1024));
                if (step == shown) return;
                shown = step;
                char line[64];
                if (total > 0) snprintf(line, sizeof(line), "Đang tải về… %u%%", static_cast<unsigned>(done * 100 / total));
                else snprintf(line, sizeof(line), "Đang tải về… %.1f MB", done / (1024.0 * 1024.0));
                panel_.UpdateBusy(line);
            },
            &error);
        NoteActivity();
        opds_status_ = ok ? "Đã tải về thư mục books." : "Không tải được (" + error + ").";
        ShowOpdsBook();
    }

    // Search: the keyboard for the words, then the places in TocView.
    void OpenSearch() {
        searching_ = true;
        mode_ = Mode::NoteEdit;
        note_editor_.Open("Gõ từ cần tìm, có dấu hay không đều được", search_query_, "Tìm trong sách", "Tìm ›", true);
        g_presses.Clear();
    }

    void RunSearch(const std::string& query) {
        searching_ = false;
        search_query_ = query;
        DrawBanner("Đang tìm…");
        search_rows_ = SearchBook(book_, query);
        mode_ = Mode::Toc;
        toc_list_ = TocList::Search;
        search_title_ = "‹ " + std::to_string(search_rows_.size()) + (search_rows_.size() >= 200 ? "+" : "") + " chỗ";
        toc_.Open(&search_rows_, reader_.Position(), search_title_.c_str(), "Tìm lại ›",
                  "Không tìm thấy trong sách.");
    }

    // The contents or (bookmarks) the bookmarks, in the same list view.
    void OpenToc(bool bookmarks) {
        mode_ = Mode::Toc;
        toc_list_ = bookmarks ? TocList::Bookmarks : TocList::Contents;
        toc_bookmarks_ = bookmarks;
        if (bookmarks) {
            toc_.Open(&bookmarks_.Rows(), reader_.Position(), "‹ Dấu trang", "Mục lục ›",
                      "Chưa có dấu trang: chạm góc trên bên phải trang.");
        } else {
            toc_.Open(&book_.Toc(), reader_.Position());
        }
    }

    // Light from the page's edges (as dpReader): a vertical drag that starts
    // within kEdge px of the left edge sets the brightness (up: brighter;
    // from off it switches the light on, down to 0 off), of the right edge
    // the warmth (up: warmer). Applied while the finger moves, saved at lift.
    static constexpr int kEdge = 48;
    static constexpr int kEdgeRange = 600; // px of drag for 0..100 %

    void OnTouchMove(const metalio_touch_point_t& p) {
        if (!edge_checked_) {
            edge_checked_ = true;
            edge_ = 0;
            const bool page = mode_ == Mode::Reader && !reader_.Selecting() && !reader_.NoteOpen() && !reader_.MenuOpen();
            if (page && p.start_x < kEdge && KeyMap::Get().EdgeBrightness()) edge_ = 1;
            if (page && p.start_x >= METALIO_LOGICAL_W - kEdge && KeyMap::Get().EdgeWarmth()) edge_ = 2;
            const Settings& cfg = Settings::Get();
            edge_from_ = edge_ == 1 ? (light_on_ ? cfg.LightLevel() : 0) : cfg.LightWarmth();
            edge_value_ = edge_from_;
        }
        if (edge_ == 0) return;
        const int dx = p.x - p.start_x, dy = p.y - p.start_y;
        if (!edge_active_ && (std::abs(dy) < 16 || std::abs(dy) <= std::abs(dx))) return;
        if (edge_ == 2 && !light_on_) return; // warmth only with the light on
        edge_active_ = true;
        const int v = std::clamp(edge_from_ - dy * 100 / kEdgeRange, 0, 100);
        if (v == edge_value_) return;
        edge_value_ = v;
        Frontlight& fl = Frontlight::GetInstance();
        if (edge_ == 2) {
            fl.SetWarmth(static_cast<uint8_t>(v));
        } else if (v > 0) {
            if (!light_on_) {
                light_on_ = true;
                fl.SetWarmth(static_cast<uint8_t>(Settings::Get().LightWarmth()));
            }
            fl.SetBrightness(static_cast<uint8_t>(v));
        } else {
            light_on_ = false;
            ApplyLight();
        }
    }

    /** End of a touch: true if it was an edge drag (then it does nothing else). */
    bool EndEdgeDrag() {
        const bool active = edge_active_;
        if (active) {
            Settings& cfg = Settings::Get();
            if (edge_ == 2) cfg.SetLightWarmth(edge_value_);
            else if (edge_value_ > 0) cfg.SetLightLevel(edge_value_);
            cfg.SetLightWasOn(light_on_); // the swipe may have switched it on
            ESP_LOGI(TAG, "light from the edge: %s %d%%", edge_ == 2 ? "warmth" : "brightness", edge_value_);
        }
        edge_checked_ = edge_active_ = false;
        edge_ = 0;
        return active;
    }

    // A touch while words are selected: a bar button, or anywhere else to cancel.
    // Reading page (as CrossInk and dpReader): swipe left/right turns the
    // page, a vertical swipe opens the menu; a tap on the left third goes
    // back, on the right third forward, in the middle opens the menu.
    void OnReaderTouch(const metalio_touch_point_t& p) {
        constexpr int kW = METALIO_LOGICAL_W;
        constexpr int kSwipeX = 60, kSwipeY = 100; // px from where the finger went down
        const int dx = p.x - p.start_x, dy = p.y - p.start_y;
        const bool swipe_x = std::abs(dx) >= kSwipeX && std::abs(dx) > std::abs(dy);
        const bool swipe_y = std::abs(dy) >= kSwipeY && std::abs(dy) > std::abs(dx);
        if (ai_sheet_open_) {
            OnAiSheetTouch(p);
        } else if (reader_.NoteOpen()) {
            if (reader_.HitSaveWord(p.start_x, p.start_y)) {
                SaveWord();
            } else {
                reader_.CloseNote();
            }
        } else if (reader_.MenuOpen()) {
            if (swipe_y && dy > 0) { // pulled down: close
                reader_.CloseMenu();
            } else if (!swipe_x && !swipe_y) {
                const ReaderView::MenuResult r = reader_.MenuTouch(p.start_x, p.start_y);
                if (r == ReaderView::MenuResult::OpenToc) OpenToc(false);
                if (r == ReaderView::MenuResult::OpenBookmarks) OpenToc(true);
                if (r == ReaderView::MenuResult::Search) OpenSearch();
                if (r == ReaderView::MenuResult::Sync) SyncBook();
                if (r == ReaderView::MenuResult::Ai) OpenAiSheet(false);
            }
        } else if (swipe_x) {
            reader_.Turn(dx < 0 ? 1 : -1);
        } else if (swipe_y) {
            reader_.OpenMenu();
        } else if (ReaderView::HitBookmarkCorner(p.start_x, p.start_y) && bookmarks_.Enabled()) {
            reader_.ToggleBookmark();
        } else if (const size_t note = reader_.NoteAt(p.start_x, p.start_y); note != static_cast<size_t>(-1)) {
            reader_.ShowNote(note);
        } else if (p.start_x < kW / 3) {
            reader_.Turn(-1);
        } else if (p.start_x >= kW * 2 / 3) {
            reader_.Turn(1);
        } else {
            reader_.OpenMenu();
        }
    }

    void OnSelectionTouch(const metalio_touch_point_t& p) {
        const size_t begin = reader_.SelectionBegin(), end = reader_.SelectionEnd();
        switch (reader_.SelectionHit(p.start_x, p.start_y)) {
        case ReaderView::SelectionAction::Lookup:
            reader_.EndSelection(false);
            LookUp(reader_.PlainText(begin, end), begin);
            return;
        case ReaderView::SelectionAction::Highlight:
            if (!highlights_.Add(begin, end)) ESP_LOGW(TAG, "highlight not saved");
            break;
        case ReaderView::SelectionAction::Ai:
            ai_selection_ = reader_.PlainText(begin, end);
            ai_selection_at_ = begin;
            ai_selection_end_ = end;
            reader_.EndSelection(false);
            OpenAiSheet(true);
            return;
        case ReaderView::SelectionAction::Remove:
            highlights_.RemoveOverlapping(begin, end);
            break;
        case ReaderView::SelectionAction::Note: {
            // The note belongs to a highlight: the one selected, or a new one.
            if (!highlights_.Overlaps(begin, end) && !highlights_.Add(begin, end)) {
                ESP_LOGW(TAG, "highlight not saved");
                break;
            }
            const Highlight* h = highlights_.Find(begin, end);
            if (h == nullptr) break;
            note_begin_ = h->begin;
            reader_.EndSelection(false);
            mode_ = Mode::NoteEdit;
            note_editor_.Open(h->quote, h->note);
            g_presses.Clear(); // the tap on "Ghi chú" is not a key
            g_press_count.store(0);
            g_lift_taps.store(0);
            return;
        }
        default:
            break;
        }
        reader_.EndSelection();
    }

    // ---- "Giải thích / Dịch / Tóm tắt" (the selection bar's "Hỏi AI", the menu's "AI") ----
    enum class AiAsk { kExplain, kTranslate, kSummarize, kSummarizeChapter, kPick };

    void OpenAiSheet(bool selection) {
        ai_on_selection_ = selection;
        ai_sheet_open_ = true;
        ai_rows_.clear();
        std::vector<ui::Sheet::Row> rows;
        auto add = [&](AiAsk a, const char* label, const char* note) {
            ai_rows_.push_back(a);
            rows.push_back({label, note});
        };
        if (selection) {
            add(AiAsk::kExplain, "Giải thích", "Ý nghĩa, từ khó, bối cảnh");
            add(AiAsk::kTranslate, "Dịch", "Sang tiếng Việt (tiếng Việt: sang tiếng Anh)");
            add(AiAsk::kSummarize, "Tóm tắt", "Ý chính trong vài câu");
        } else {
            add(AiAsk::kExplain, "Giải thích trang này", "");
            add(AiAsk::kTranslate, "Dịch trang này", "");
            add(AiAsk::kSummarize, "Tóm tắt trang này", "");
            if (reader_.CurrentChapter() != nullptr) add(AiAsk::kSummarizeChapter, "Tóm tắt chương đến trang này", "");
        }
        const std::string pick = aiui::PickSummary(aiui::PickFor::kText);
        ai_rows_.push_back(AiAsk::kPick);
        rows.push_back({"Đổi AI ›", pick});
        reader_.Show(METALIO_REFRESH_GRAY, false); // the page under the sheet
        const AiVendor v = AiConfig::Get().TextProvider();
        const std::string by = TypedAiUnavailable() ? "Cần key Gemini, ChatGPT hoặc Claude · Cài đặt › Trợ lý AI"
                                                    : std::string("Trả lời bởi ") + AiVendorName(v) +
                                                          " · cần Wi-Fi · đổi trong Cài đặt › Trợ lý AI";
        ai_sheet_.Draw(selection ? "Hỏi AI về đoạn chọn" : "Hỏi AI về trang này", by, rows,
                       -1, false);
        metalio_panel_refresh(METALIO_REFRESH_GRAY);
    }

    void OnAiSheetTouch(const metalio_touch_point_t& p) {
        const int i = ai_sheet_.Hit(p.start_x, p.start_y);
        ai_sheet_open_ = false;
        if (i < 0 || i >= static_cast<int>(ai_rows_.size())) {
            reader_.Show(METALIO_REFRESH_GRAY);
            return;
        }
        const AiAsk a = ai_rows_[i];
        if (a == AiAsk::kPick) { // who answers, the model, the effort; then the sheet again
            const bool was_online = Wifi::Get().Connected();
            bool joined = false;
            aiui::PickAi(aiui::PickFor::kText, [&joined] {
                if (Wifi::Get().Connected()) return true;
                joined = Wifi::Get().ConnectSaved();
                return joined;
            });
            if (joined && !was_online) Wifi::Get().Stop();
            g_presses.Clear();
            NoteActivity();
            OpenAiSheet(ai_on_selection_);
            return;
        }
        std::string text, quote;
        if (ai_on_selection_) {
            text = quote = ai_selection_;
        } else {
            size_t from = reader_.Position();
            if (a == AiAsk::kSummarizeChapter && reader_.CurrentChapter() != nullptr) from = reader_.CurrentChapter()->offset;
            text = reader_.PlainText(from, reader_.PageEnd());
            if (text.empty() && from != reader_.Position()) text = reader_.PlainText(reader_.Position(), reader_.PageEnd());
            const TocEntry* chapter = reader_.CurrentChapter();
            quote = (chapter ? chapter->label : book_.Title()) + (a == AiAsk::kSummarizeChapter ? " · đến trang này" : " · trang này");
        }
        if (text.empty()) {
            reader_.Show(METALIO_REFRESH_GRAY);
            return;
        }
        const AiTask task = a == AiAsk::kExplain ? AiTask::kExplain : a == AiAsk::kTranslate ? AiTask::kTranslate
                                                                                             : AiTask::kSummarize;
        AskAi(task, text, quote);
    }

    // Typed questions with nobody to answer them: the public xiaozhi server only talks.
    static bool TypedAiUnavailable() {
        const AiConfig& ai = AiConfig::Get();
        return ai.TextProvider() == AiVendor::kXiaozhi && ai.XiaozhiServer().empty();
    }

    // The answer screen (it owns the loop until left); Wi-Fi joined for it and left again.
    void AskAi(AiTask task, const std::string& text, const std::string& quote) {
        const bool was_online = Wifi::Get().Connected();
        if (TypedAiUnavailable()) { // says why at once, no Wi-Fi needed
            ai_answer_.Run(AiTaskName(task), quote, {{true, AiTaskPrompt(task, text, book_.Title())}});
            g_presses.Clear();
            NoteActivity();
            reader_.Show(METALIO_REFRESH_GRAY);
            return;
        }
        auto back = [this] {
            mode_ = Mode::Reader;
            reader_.Show(METALIO_REFRESH_GRAY);
        };
        if (!EnsureOnline("Trợ lý AI", [this, task, text, quote] { AskAi(task, text, quote); }, back)) return;
        mode_ = Mode::Reader;
        ai_answer_.Run(AiTaskName(task), quote, {{true, AiTaskPrompt(task, text, book_.Title())}});
        if (!was_online) Wifi::Get().Stop();
        g_presses.Clear();
        NoteActivity();
        reader_.Show(METALIO_REFRESH_GRAY);
    }

    // ---- Trợ lý AI: settings, pasting keys from a phone, the voice screen, device tools ----
    void ShowAiSettings() {
        mode_ = Mode::AiSettings;
        ai_settings_.Show();
    }

    void OnAiSettingsTouch(const metalio_touch_point_t& p, Gesture g) {
        if (g == Gesture::kEdgeBack) {
            if (!ai_settings_.CloseSheet()) ShowSettings();
            return;
        }
        if (g != Gesture::kTap) return;
        const AiSettingsView::Action a = ai_settings_.Touch(p.start_x, p.start_y);
        const std::string name = AiVendorName(a.vendor);
        switch (a.event) {
        case AiSettingsView::Event::kBack:
            ai_settings_.SetStatus("");
            ShowSettings();
            break;
        case AiSettingsView::Event::kTypeKey:
            ai_typing_vendor_ = a.vendor;
            StartTyping(Typing::AiKey, ("Key " + name).c_str(), "Dán hoặc gõ key (sau khi lưu chỉ hiện 4 ký tự cuối)", "",
                        "Lưu ›", true);
            break;
        case AiSettingsView::Event::kTypeModel:
            ai_typing_vendor_ = a.vendor;
            StartTyping(Typing::AiModel, ("Mô hình " + name).c_str(),
                        "Tên mô hình, ví dụ " + std::string(AiDefaultModel(a.vendor)), AiConfig::Get().Model(a.vendor),
                        "Lưu ›", true);
            break;
        case AiSettingsView::Event::kTypeServer:
            StartTyping(Typing::AiServer, "Server xiaozhi", "Địa chỉ OTA; để trống: xiaozhi.me công cộng",
                        AiConfig::Get().XiaozhiServer(), "Lưu ›", true);
            break;
        case AiSettingsView::Event::kPaste:
            StartAiPaste();
            break;
        case AiSettingsView::Event::kAssistant:
            OpenAssistant(true);
            break;
        default:
            break;
        }
    }

    // The device's Wi-Fi page with a pairing code; a QR code takes the phone there.
    void StartAiPaste() {
        if (!EnsureOnline("Dán key", [this] { StartAiPaste(); }, [this] { ShowAiSettings(); })) return;
        if (!server_.Start()) {
            ai_settings_.SetStatus("Không mở được trang web của máy");
            ShowAiSettings();
            return;
        }
        char code[8];
        snprintf(code, sizeof(code), "%06u", static_cast<unsigned>(esp_random() % 1000000));
        server_.SetAiPairing(code);
        server_.SetProtected(book_.Path());
        ai_paste_url_ = "http://" + Wifi::Get().Ip() + "/ai?c=" + code;
        ai_paste_shown_ = 0;
        mode_ = Mode::AiPaste;
        UpdateStatusLine();
        ai_settings_.ShowPaste(Wifi::Get().SavedSsid(), ai_paste_url_, {});
    }

    void PollAiPaste() {
        if (mode_ != Mode::AiPaste || !server_.Running()) return;
        NoteActivity();
        const std::vector<std::string> got = server_.AiReceived();
        if (got.size() != ai_paste_shown_) {
            ai_paste_shown_ = got.size();
            ai_settings_.ShowPaste(Wifi::Get().SavedSsid(), ai_paste_url_, got);
        }
    }

    void EndAiPaste() {
        server_.SetAiPairing("");
        server_.Stop();
        Wifi::Get().Stop();
        UpdateStatusLine();
    }

    void OnAiPasteTouch(const metalio_touch_point_t& p, Gesture g) {
        if (g == Gesture::kEdgeBack || (g == Gesture::kTap && ai_settings_.HitPasteDone(p.start_x, p.start_y))) {
            const size_t got = server_.AiReceived().size();
            if (got > 0) { // Wi-Fi is on: ask each keyed vendor which models its key may use
                panel_.ShowBusy("Trợ lý AI", "Đang lấy danh sách mô hình theo key…");
                for (const AiVendor v : {AiVendor::kGemini, AiVendor::kChatGpt, AiVendor::kClaude}) {
                    if (AiConfig::Get().HasKey(v)) {
                        const std::string err = AiRefreshModels(v);
                        if (!err.empty()) ESP_LOGW(TAG, "%s models: %s", AiVendorId(v), err.c_str());
                    }
                }
            }
            EndAiPaste();
            ai_settings_.SetStatus(got ? "Đã nhận key" : "");
            ShowAiSettings();
        }
    }

    // Thêm › Trợ lý AI (or the settings' xiaozhi row): the voice screen owns the loop until left.
    void OpenAssistant(bool from_settings) {
        WaitDeskFetch();
        // On only because the last visit left it on: still ours to turn off.
        const bool was_online = Wifi::Get().Connected() && ai_wifi_off_at_ == 0;
        AssistantView::Hooks hooks;
        hooks.wifi_on = [] {
            Wifi& w = Wifi::Get();
            if (w.Connected()) return true;
            // No clock sync here: it waited 10 s where NTP is blocked, and TLS works without it.
            return w.ConnectSaved();
        };
        ai_wifi_off_at_ = 0; // ours again (left on from the last visit, or joined now)
        hooks.wifi_off = [this, was_online](bool leaving) {
            if (!was_online && Wifi::Get().Connected()) {
                // Left: on for two more minutes, so coming back skips joining (~3-8 s).
                if (leaving) ai_wifi_off_at_ = esp_timer_get_time() + kAiWifiLingerUs;
                else Wifi::Get().Stop();
            }
            UpdateStatusLine();
        };
        hooks.tool = [this](const AiTool& t, const AiToolArgs& args, bool* error) { return RunAiTool(t, args, error); };
        ai_pending_book_.clear();
        assistant_.Run(hooks);
        g_presses.Clear();
        NoteActivity();
        UpdateStatusLine();
        if (!ai_pending_book_.empty()) {
            const std::string path = std::move(ai_pending_book_);
            ai_pending_book_.clear();
            if (OpenBook(path)) return;
        }
        if (from_settings) ShowAiSettings();
        else ShowExplore();
    }

    // A device tool the assistant asked for. Only these: never OTA, reset, keys or deleting.
    std::string RunAiTool(const AiTool& tool, const AiToolArgs& args, bool* error) {
        const std::string name = tool.name;
        auto arg = [&args](const char* k) {
            const auto it = args.find(k);
            return it == args.end() ? std::string() : it->second;
        };
        auto fail = [error](const std::string& why) {
            *error = true;
            return why;
        };
        const bool book_open = !book_.Path().empty();
        if (name == "get_current_page") {
            if (!book_open) return fail("Chưa mở cuốn sách nào.");
            const TocEntry* chapter = reader_.CurrentChapter();
            std::string page = reader_.PlainText(reader_.Position(), reader_.PageEnd());
            if (page.size() > 4000) page.resize(4000);
            return "Sách: " + book_.Title() + (chapter ? "\nChương: " + chapter->label : std::string()) + "\nĐã đọc " +
                   std::to_string(reader_.ProgressPercent()) + "%\nChữ trên trang:\n" + page;
        }
        if (name == "get_selection") {
            if (ai_selection_.empty()) return fail("Người dùng chưa chọn đoạn nào (giữ ngón tay trên chữ để chọn).");
            return ai_selection_;
        }
        if (name == "add_note") {
            if (!book_open) return fail("Chưa mở cuốn sách nào.");
            if (ai_selection_.empty() || ai_selection_end_ <= ai_selection_at_) {
                return fail("Hãy chọn một đoạn chữ trong sách trước (giữ ngón tay trên chữ), rồi nhờ thêm ghi chú.");
            }
            if (!highlights_.Overlaps(ai_selection_at_, ai_selection_end_) &&
                !highlights_.Add(ai_selection_at_, ai_selection_end_)) {
                return fail("Không lưu được ghi chú.");
            }
            const Highlight* h = highlights_.Find(ai_selection_at_, ai_selection_end_);
            if (h == nullptr || !highlights_.SetNote(h->begin, arg("text"))) return fail("Không lưu được ghi chú.");
            return "Đã thêm ghi chú vào đoạn đã chọn.";
        }
        if (name == "lookup_word") {
            if (!dict_.Available()) dict_.Scan();
            if (!dict_.Available()) return fail("Máy chưa có từ điển (thư mục /dict trên thẻ nhớ).");
            Dictionary::Result r;
            if (!dict_.Lookup(arg("word"), &r)) return fail("Không thấy từ này trong từ điển.");
            std::string text = r.headword + " (" + r.dictionary + "): " + r.text;
            if (text.size() > 2000) text.resize(2000);
            return text;
        }
        if (name == "pomodoro") {
            desk::Pomodoro& pomo = DeskService::Get().Pomodoro();
            const std::string action = arg("action");
            if (action == "toggle") {
                pomo.toggle(DeskService::Seconds());
            } else if (action == "stop") {
                pomo.reset();
            } else if (action != "status") {
                return fail("action phải là toggle, stop hoặc status.");
            }
            if (pomo.running()) {
                return "Pomodoro đang chạy, vòng " + std::to_string(pomo.round()) + "/" + std::to_string(pomo.rounds()) + ".";
            }
            if (pomo.paused()) return "Pomodoro đang tạm dừng.";
            return "Pomodoro đang tắt.";
        }
        if (name == "list_books" || name == "open_book") {
            const std::string q = FoldForSearch(arg(name == "open_book" ? "title" : "query"));
            std::string list, found_path, found_title;
            int n = 0;
            for (const auto& [path, title] : library_.Books()) {
                if (!q.empty() && FoldForSearch(title).find(q) == std::string::npos) continue;
                if (found_path.empty()) {
                    found_path = path;
                    found_title = title;
                }
                if (n++ < 40) list += title + "\n";
            }
            if (name == "list_books") return n == 0 ? fail("Không có sách nào khớp.") : list;
            if (found_path.empty()) return fail("Không thấy sách nào có tên như vậy.");
            ai_pending_book_ = found_path;
            return "Sẽ mở \"" + found_title + "\" khi người dùng đóng màn trợ lý.";
        }
        return fail("Công cụ này không có trên máy.");
    }

    // Dictionary (StarDict files in /sd/dict): the entry in a box over the page.
    void LookUp(const std::string& selection, size_t at) {
        looked_up_ = Dictionary::Result();
        looked_up_at_ = at;
        const std::string word = Dictionary::Clean(selection);
        if (!dict_.Available()) dict_.Scan(); // copied over USB since boot
        if (!dict_.Available()) {
            reader_.ShowDefinition(word, "Chưa có từ điển. Chép từ điển StarDict (các tệp .ifo, .idx, .dict hoặc "
                                         ".dict.dz) vào thư mục dict trên thẻ nhớ.",
                                   false, false);
        } else if (!dict_.Lookup(word, &looked_up_)) {
            reader_.ShowDefinition(word, "Không có trong từ điển.", false, false);
        } else {
            reader_.ShowDefinition(looked_up_.headword + "  ·  " + looked_up_.dictionary, looked_up_.text, true, false);
        }
    }

    // "Lưu từ": the word, its first lines and the sentence's book go to a
    // Markdown word list next to the highlights (/sd/notes/Từ vựng.md).
    void SaveWord() {
        if (looked_up_.headword.empty()) return;
        mkdir(INKDESK_NOTES_DIR, 0775);
        const std::string path = std::string(INKDESK_NOTES_DIR) + "/Từ vựng.md";
        struct stat st = {};
        const bool fresh = stat(path.c_str(), &st) != 0;
        if (FILE* f = fopen(path.c_str(), "ab")) {
            if (fresh) fprintf(f, "# Từ vựng\n\n");
            std::string gist = looked_up_.text.substr(0, looked_up_.text.find('\n'));
            if (gist.size() > 200) {
                size_t cut = 200;
                while (cut > 0 && (static_cast<unsigned char>(gist[cut]) & 0xC0) == 0x80) --cut; // not inside a letter
                gist = gist.substr(0, cut) + "…";
            }
            fprintf(f, "- **%s**: %s _(%s)_\n", looked_up_.headword.c_str(), gist.c_str(), book_.Title().c_str());
            fclose(f);
            ESP_LOGI(TAG, "word \"%s\" saved to %s", looked_up_.headword.c_str(), path.c_str());
        }
        reader_.ShowDefinition(looked_up_.headword + "  ·  " + looked_up_.dictionary, looked_up_.text, false, true);
    }

    void CloseNoteEditor() {
        if (typing_ != Typing::None) {
            FinishTyping(false);
            return;
        }
        if (!wifi_password_for_.empty()) { // the password box: back to the networks
            wifi_password_for_.clear();
            ShowWifiList();
            return;
        }
        searching_ = false;
        mode_ = Mode::Reader;
        reader_.Show(METALIO_REFRESH_CLEAN); // clears what the fast key updates left behind
    }

    // +1 forward / -1 back for a volume key in a book ("Phím âm lượng").
    static int KeyDirection(int k) {
        const int forward = k == kVolDown ? 1 : -1;
        return Settings::Get().Index(Setting::kKeyDirection) == 0 ? forward : -forward;
    }

    /** Volume keys in a book act on release, so that holding them can step chapters. */
    bool WantsKeyHold() const { return ReadingPage() || mode_ == Mode::Apps; }

    // The page of a book, nothing over it: the keys do what Settings › Phím gives them.
    bool ReadingPage() const {
        return mode_ == Mode::Reader && !ai_sheet_open_ && !reader_.Selecting() && !reader_.NoteOpen() && !reader_.MenuOpen();
    }

    static KeyMap::Input InputOf(int k) {
        return k == kVolUp ? KeyMap::kVolUp : (k == kVolDown ? KeyMap::kVolDown : KeyMap::kBoot);
    }

    // An action given to a key (KeyMap), on the reading page.
    void RunAction(KeyMap::Action a) {
        ESP_LOGI(TAG, "key action: %s", KeyMap::ActionName(a));
        switch (a) {
        case KeyMap::kNone: break;
        case KeyMap::kNextPage: reader_.Turn(1); break;
        case KeyMap::kPrevPage: reader_.Turn(-1); break;
        case KeyMap::kNextChapter:
        case KeyMap::kPrevChapter:
            MetalioVibe_Pulse();
            reader_.StepChapter(a == KeyMap::kNextChapter ? 1 : -1);
            break;
        case KeyMap::kToggleLight: ToggleLight(); break;
        case KeyMap::kQuickPanel: OpenQuick(); break;
        case KeyMap::kReaderMenu: reader_.OpenMenu(); break;
        case KeyMap::kContents: OpenToc(false); break;
        case KeyMap::kBookmark:
            if (bookmarks_.Enabled()) reader_.ToggleBookmark();
            break;
        case KeyMap::kSearch: OpenSearch(); break;
        case KeyMap::kSync:
            // As the menu's button (UpdateSyncButton): an EPUB only. A TXT book has no
            // xpointer, and an empty place would be sent to the server for it.
            if (KoSync::Get().Configured() && !book_.Spine().empty()) SyncBook();
            break;
        case KeyMap::kHome: LeaveReader(ui::Tab::kToday); break;
        case KeyMap::kLibrary: LeaveReader(ui::Tab::kLibrary); break;
        case KeyMap::kDesk:
            LeaveReader(ui::Tab::kNone);
            ShowDesk();
            break;
        case KeyMap::kSleep: Standby(); break;
        case KeyMap::kCleanScreen: reader_.Show(METALIO_REFRESH_CLEAN); break;
        case KeyMap::kFontBigger:
        case KeyMap::kFontSmaller:
            if (Settings::Get().Step(Setting::kFontSize, a == KeyMap::kFontBigger ? 1 : -1)) {
                Apply(Setting::kFontSize);
                reader_.Show(METALIO_REFRESH_FULL);
            }
            break;
        case KeyMap::kLeaveBook:
            LeaveReader(tab_ == ui::Tab::kToday ? ui::Tab::kToday : ui::Tab::kLibrary);
            break;
        case KeyMap::kActionCount: break;
        }
    }

    // Out of the book (its place sent first with automatic sync); kNone: no tab drawn.
    void LeaveReader(ui::Tab to) {
        if (AutoSyncOn()) {
            DrawBanner("Đang gửi vị trí đọc…");
            PushQuietly();
        }
        LeaveBook();
        if (to != ui::Tab::kNone) GoTab(to);
    }

    // A key went down: a short tick of the motor when chosen (the long-press
    // buzz follows the same strength).
    void KeyTick() { Tick(KeyMap::Get().Haptic()); }
    // A finger touched the screen.
    void TouchTick() { Tick(KeyMap::Get().TouchHaptic()); }

    // The same short tick for every tap: only its length follows the chosen
    // strength. It ends here, before the tap's work (drawing, saving) starts,
    // so a heavy screen no longer stretches it.
    static void Tick(int level) {
        MetalioVibe_SetIntensity(static_cast<uint8_t>(std::max(1, KeyMap::Get().Haptic()))); // the long-press buzz
        static constexpr int kTapMs[] = {0, 12, 18, 25}; // Nhẹ, Vừa, Mạnh
        if (level > 0) MetalioVibe_Tap(kTapMs[std::min(level, 3)]);
    }

    // The power key's short press.
    // In a book: the action chosen for it. Elsewhere the chosen action too when it
    // means something outside a book (sleep, the light, the quick panel); a book
    // action (a page, a chapter, the menu…) switches the light there instead.
    void OnPowerClick() {
        const KeyMap::Action a = KeyMap::Get().Short(KeyMap::kPower);
        if (ReadingPage()) {
            RunAction(a);
            return;
        }
        switch (a) {
        case KeyMap::kSleep:
            if (mode_ != Mode::Usb) Standby(); // not while the PC has the card (as MaybeStandby)
            break;
        case KeyMap::kQuickPanel:
            if (mode_ == Mode::Quick) CloseQuick();
            else if (mode_ != Mode::Game && QuickAllowed()) OpenQuick();
            else ToggleLight(); // the game (its own loop) or a screen without the panel
            break;
        case KeyMap::kNone: break;
        default: ToggleLight(); break;
        }
    }

    // The three touch keys under the screen (0 left, 1 middle, 2 right).
    void OnTouchKey(int key, bool long_press) {
        static const KeyMap::Input kInputs[] = {KeyMap::kTouchHome, KeyMap::kTouchPrev, KeyMap::kTouchNext};
        ESP_LOGI(TAG, "touch key %d %s", key, long_press ? "held" : "pressed");
        if (ReadingPage()) {
            const KeyMap& km = KeyMap::Get();
            RunAction(long_press ? km.Long(kInputs[key]) : km.Short(kInputs[key]));
            return;
        }
        if (mode_ == Mode::NoteEdit || mode_ == Mode::Usb) return;
        if (mode_ == Mode::Apps && apps_app_.Running()) { // left back (held: Hôm nay), middle left, right right (held: confirm)
            if (key == 0) {
                if (long_press) HoldHome();
                else apps_app_.Back();
            } else if (key == 1) {
                apps_app_.Key("left");
            } else {
                apps_app_.Key(long_press ? "confirm" : "right");
            }
            return;
        }
        // Elsewhere (the owner's layout): left back one level, held Hôm nay;
        // middle to the left (previous page), right to the right.
        if (key == 0) {
            if (long_press) HoldHome();
            else BackOneLevel();
        } else {
            OnKey(key == 1 ? kVolUp : kVolDown);
        }
    }

    // The left touch key held: Hôm nay from any screen, left the way its own back
    // would leave it (no book server, Wi-Fi or task waiting for a network kept behind).
    void HoldHome() {
        if (mode_ == Mode::Quick) mode_ = quick_under_;
        switch (mode_) {
        case Mode::Apps:
            apps_app_.Close(); // the app ends (on_exit), the link and its radio off
            break;
        case Mode::Reader:
        case Mode::Toc:
        case Mode::Highlights:
            LeaveReader(ui::Tab::kToday);
            return;
        case Mode::SyncChoice: // nothing pushed: the choice was not made
            Wifi::Get().Stop();
            LeaveBook();
            break;
        case Mode::Transfer:
            EndTransfer();
            break;
        case Mode::Wifi:
            net_after_ = nullptr;
            net_cancel_ = nullptr;
            StopWifi();
            break;
        case Mode::AiPaste:
            EndAiPaste();
            break;
        case Mode::Kosync:
        case Mode::Opds:
        case Mode::OpdsBook:
            StopWifi();
            break;
        case Mode::Pokemon:
            pokemon_app_.Close();
            break;
        case Mode::NoteEdit: {
            // The keyboard is over another screen: drop what it was typing for,
            // or the next note's Save would finish this (a stale typing_ /
            // password / search) and the note would be lost.
            const Typing what = typing_;
            const bool password = !wifi_password_for_.empty();
            typing_ = Typing::None;
            pk_typing_done_ = nullptr;
            wifi_password_for_.clear();
            searching_ = false;
            if (what == Typing::None && !password) { // a highlight's note or the search box: a book is open
                LeaveReader(ui::Tab::kToday);
                return;
            }
            switch (what) {
            case Typing::PokemonText:
                pokemon_app_.Close();
                break;
            case Typing::KoServer:
            case Typing::KoUser:
            case Typing::KoPass:
            case Typing::OpdsUrl:
            case Typing::OpdsSearch:
            case Typing::WifiSsid:
            case Typing::None: // the Wi-Fi password
                net_after_ = nullptr;
                net_cancel_ = nullptr;
                StopWifi();
                break;
            default:
                break;
            }
            break;
        }
        default:
            break;
        }
        GoTab(ui::Tab::kToday);
    }

    // One level up from where we are; the tabs go to Hôm nay.
    void BackOneLevel() {
        switch (mode_) {
        case Mode::Today:
            break;
        case Mode::Explore:
            if (explore_.Arranging()) { // BOOT ends arranging, as "Xong"
                ShowExplore();
                break;
            }
            GoTab(ui::Tab::kToday);
            break;
        case Mode::Library:
            GoTab(ui::Tab::kToday);
            break;
        case Mode::Settings:
            if (!settings_.Back()) GoTab(ui::Tab::kToday);
            break;
        case Mode::LibHold:
            ShowLibrary();
            break;
        case Mode::Quick:
            CloseQuick();
            break;
        case Mode::Desk:
            GoTab(tab_);
            break;
        case Mode::Files:
            if (!files_.Up()) ShowExplore();
            break;
        case Mode::Pokemon:
            pokemon_app_.Back();
            break;
        case Mode::Apps:
            apps_app_.Back();
            break;
        default:
            OnKey(kBoot); // each screen's own back (the reader's menu, the contents, the network screens)
            break;
        }
    }

    void OnKeyLong(int k) {
        if (mode_ == Mode::Apps) { // BOOT held: out of the app, whatever it does; a volume key held: once more
            if (k == kBoot) apps_app_.ForceQuit();
            else OnKey(k);
            return;
        }
        if (!ReadingPage()) return;
        RunAction(KeyMap::Get().Long(InputOf(k)));
    }

    // The light schedule ("Tự bật/tắt đèn lúc"): checked once a minute, acts
    // at the hour only, so a light switched by hand stays until the next one.
    void CheckLightSchedule() {
        if (!MetalioRtc_TimeValid()) return;
        const time_t now = time(nullptr);
        struct tm local = {};
        localtime_r(&now, &local);
        const int minute = local.tm_hour * 60 + local.tm_min;
        if (minute == last_schedule_minute_) return;
        last_schedule_minute_ = minute;
        if (local.tm_min != 0) return;
        const Settings& cfg = Settings::Get();
        if (local.tm_hour == cfg.LightOnHour() && !light_on_) {
            ESP_LOGI(TAG, "light schedule: on");
            ToggleLight();
        } else if (local.tm_hour == cfg.LightOffHour() && light_on_) {
            ESP_LOGI(TAG, "light schedule: off");
            ToggleLight();
        }
    }

    void OnKey(int k) {
        switch (mode_) {
        case Mode::Library:
            if (k == kBoot) BackOneLevel(); // Hôm nay
            else library_.Page(k == kVolDown ? 1 : -1);
            break;
        case Mode::Reader:
            if (reader_.Selecting()) {
                reader_.EndSelection(); // any key cancels the selection
            } else if (reader_.NoteOpen()) {
                reader_.CloseNote();
            } else if (reader_.MenuOpen()) {
                reader_.CloseMenu(); // any key closes the menu
            } else {
                RunAction(KeyMap::Get().Short(InputOf(k)));
            }
            break;
        case Mode::Usb:
            if (k == kBoot) StopUsb();
            break;
        case Mode::Settings:
            if (k == kBoot) settings_.Back();
            else settings_.Touch(METALIO_LOGICAL_W / 2, METALIO_LOGICAL_H / 2,
                                 k == kVolDown ? Gesture::kSwipeLeft : Gesture::kSwipeRight);
            break;
        case Mode::Today:
        case Mode::Explore:
            break;
        case Mode::LibHold:
            mode_ = Mode::Library; // any key closes the sheet
            library_.Show();
            break;
        case Mode::Quick:
            CloseQuick();
            break;
        case Mode::Update:
            if (k == kBoot) ShowSettings();
            break;
        case Mode::Files:
            if (k == kBoot) {
                if (!files_.Up()) ShowExplore();
            } else {
                files_.Touch(0, 0, k == kVolDown ? Gesture::kSwipeLeft : Gesture::kSwipeRight);
            }
            break;
        case Mode::Pokemon:
            if (k == kBoot) pokemon_app_.Back();
            break;
        case Mode::Apps:
            if (k == kBoot) apps_app_.Back();
            else apps_app_.Key(k == kVolUp ? "up" : "down");
            break;
        case Mode::Game: // GbApp::Run reads the keys itself
            break;
        case Mode::Desk:
            if (k == kBoot) GoTab(tab_);
            else desk_.Touch(0, 0, k == kVolDown ? Gesture::kSwipeLeft : Gesture::kSwipeRight, DeskData());
            break;
        case Mode::Clock:
            if (k == kBoot) ShowSettings(); // without saving
            break;
        case Mode::Stats:
            if (k == kBoot) GoTab(tab_);
            break;
        case Mode::Wifi:
            if (k == kBoot) {
                if (wifi_sheet_open_) ShowWifiList();
                else LeaveWifi();
            }
            break;
        case Mode::Transfer:
            if (k == kBoot) StopTransfer();
            break;
        case Mode::AiSettings:
            if (k == kBoot && !ai_settings_.CloseSheet()) ShowSettings();
            break;
        case Mode::AiPaste:
            if (k == kBoot) {
                EndAiPaste();
                ShowAiSettings();
            }
            break;
        case Mode::Kosync:
            if (k == kBoot) LeaveNetScreen();
            break;
        case Mode::SyncChoice:
            if (k == kBoot) LeaveSync();
            break;
        case Mode::Opds:
            if (k == kBoot) OpdsBack();
            else opds_list_.Page(k == kVolDown ? 1 : -1);
            break;
        case Mode::OpdsBook:
            if (k == kBoot) ShowFeed();
            break;
        case Mode::Toc:
            if (k == kBoot) {
                mode_ = Mode::Reader;
                reader_.Show(METALIO_REFRESH_FULL);
            } else {
                toc_.Page(k == kVolDown ? 1 : -1);
            }
            break;
        case Mode::Highlights:
            if (k == kBoot) {
                mode_ = Mode::Toc;
                toc_.Show();
            } else {
                highlights_view_.Page(k == kVolDown ? 1 : -1);
            }
            break;
        case Mode::NoteEdit:
            if (k == kBoot) CloseNoteEditor(); // without saving
            break;
        }
    }

    void NoteActivity() { last_activity_ = esp_timer_get_time(); }

    void ToggleLight() {
        light_on_ = !light_on_;
        ApplyLight();
    }

    // Standby after the configured idle time without touch or keys (vendor: 5 minutes).
    // The power key held: the battery is cut next. The reading time (saved
    // every 5 minutes) and the game's credited minutes go to the card first,
    // as before standby, unless the PC has the card.
    void BeforePowerOff() {
        if (mode_ == Mode::Usb) return;
        stats_.Pause();
        if (sd_ok_) pokemon_reading_.Suspend(static_cast<uint32_t>(esp_timer_get_time() / 1000));
        was_reading_ = false;
    }

    // The power key held 3 s: the off screen, then the power-off pulse.
    void PowerOff() {
        ESP_LOGW(TAG, "power long press: the off screen, then the power-off pulse");
        if (mode_ == Mode::Quick) mode_ = quick_under_; // the screen to come back to
        BeforePowerOff();
        ShowPoweredOff();
        metalio_bsp_power_off_pulse();
        vTaskDelay(pdMS_TO_TICKS(3000));
        // Still running (on USB power): back to the screen.
        ESP_LOGW(TAG, "still running after the power-off pulse");
        MetalioKeys_TakePowerClick();
        RedrawCurrent();
        NoteActivity();
    }

    void MaybeStandby() {
        if (mode_ == Mode::Apps && apps_app_.KeepAwake()) { // a running timer, a game on two readers
            NoteActivity();
            return;
        }
        if (mode_ == Mode::Usb || (mode_ == Mode::Desk && metalio_battery().charging)) {
            NoteActivity(); // never while the card is on the PC, the test screen or Desk on the charger
            return;
        }
        if (esp_timer_get_time() - last_activity_ >= Settings::Get().StandbyAfterUs()) Standby();
    }

    void Poll() {
        if (mode_ == Mode::Usb) usb_.Poll();
        CheckNewFirmware();
        PollDesk();
        TrackReading();
        CheckLightSchedule();
        PollTransfer();
        PollAiPaste();
        AiConfig::Get().Flush();
        // Wi-Fi left on after Trợ lý AI: off when its time is up, unless a screen of the network uses it.
        if (ai_wifi_off_at_ != 0 && esp_timer_get_time() >= ai_wifi_off_at_) {
            ai_wifi_off_at_ = 0;
            const bool in_use = server_.Running() || mode_ == Mode::Wifi || mode_ == Mode::Transfer ||
                                mode_ == Mode::Kosync || mode_ == Mode::Opds || mode_ == Mode::OpdsBook ||
                                mode_ == Mode::Update || mode_ == Mode::AiPaste;
            if (in_use) {
                ai_wifi_off_at_ = esp_timer_get_time() + kAiWifiLingerUs; // asked again later
            } else if (Wifi::Get().Connected()) {
                ESP_LOGI(TAG, "Wi-Fi off (left on after Trợ lý AI)");
                Wifi::Get().Stop();
                UpdateStatusLine();
            }
        }
        if (mode_ == Mode::Apps) apps_app_.Tick(); // on_update, the link, a redraw the app asked for
    }

    // Reading time: activity while a book is on screen counts (ReadingStats);
    // leaving the book pauses and saves.
    void TrackReading() {
        // The keyboard counts when it is a note or a search on the book, not when it names a
        // Pokémon or types a setting or a Wi-Fi password.
        const bool reading = mode_ == Mode::Reader || mode_ == Mode::Toc || mode_ == Mode::Highlights ||
                             (mode_ == Mode::NoteEdit && typing_ == Typing::None && wifi_password_for_.empty());
        // The Pokémon leader earns time only while pages really turn (pokemon_reading.h).
        if (sd_ok_) {
            pokemon_reading_.Poll(reading, reader_.TurnCount(), reader_.ProgressPercent(),
                                  static_cast<uint32_t>(esp_timer_get_time() / 1000));
        }
        if (!reading) {
            if (was_reading_) stats_.Pause();
            was_reading_ = false;
            return;
        }
        if (!was_reading_) seen_turns_ = reader_.TurnCount();
        was_reading_ = true;
        for (; seen_turns_ < reader_.TurnCount(); ++seen_turns_) stats_.PageTurned();
        if (last_activity_ != tracked_activity_) {
            tracked_activity_ = last_activity_;
            stats_.Active(last_activity_);
        }
    }

private:
    void ShowSettings() {
        mode_ = Mode::Settings;
        tab_ = ui::Tab::kSettings;
        UpdateStatusLine();
        settings_.SetCalibratedVcom(metalio_panel_loaded_vcom());
        SettingsView::Status st;
        Wifi& w = Wifi::Get();
        st.wifi = w.Connected() ? w.SavedSsid() : (w.SavedSsid().empty() ? "Chưa nối" : w.SavedSsid() + " (tắt)");
        const KoSync& ks = KoSync::Get();
        st.sync = ks.Configured() ? ks.User() : "Chưa đăng nhập";
        if (catalogs_.empty()) LoadCatalogs();
        st.opds = std::to_string(catalogs_.size()) + " thư viện";
        st.clock = ClockText();
        DeskService& ds = DeskService::Get();
        st.desk_city = !ds.City().empty() ? ds.City() : (ds.Place().empty() ? "Theo mạng" : ds.Place() + " (theo mạng)");
        st.desk_agent = ds.Agent().empty() ? "Chưa nhập" : ds.Agent();
        st.version = updater::RunningVersion();
        {
            const AiConfig& ai = AiConfig::Get();
            const AiVendor v = ai.Provider();
            st.ai = AiVendorName(v);
            if (v != AiVendor::kXiaozhi && !ai.HasKey(v)) st.ai += " (chưa có key)";
            if (v == AiVendor::kXiaozhi && !ai.XiaozhiActivated()) st.ai += " (chưa kích hoạt)";
        }
        settings_.SetStatus(st);
        settings_.Show();
    }

    // Put a setting into effect (after loading or changing it).
    void Apply(Setting s) {
        const Settings& cfg = Settings::Get();
        switch (s) {
        case Setting::kBlackDepth:
            // A VCOM calibrated for this unit (read from the Bluetooth chip) wins.
            if (metalio_panel_loaded_vcom() == 0) metalio_panel_set_vcom(cfg.BlackDepthMv());
            break;
        case Setting::kLightColor:
        case Setting::kLightLevel:
            if (light_on_) ApplyLight();
            break;
        case Setting::kCleanEvery:
            reader_.SetCleanEvery(cfg.CleanEvery());
            break;
        case Setting::kWordSpacing:
        case Setting::kLetterSpacing:
        case Setting::kFontSize:
        case Setting::kLineSpacing:
        case Setting::kMargin:
        case Setting::kAlign:
        case Setting::kIndent:
        case Setting::kParagraphGap:
        case Setting::kFontFamily:
            reader_.SetLayout(cfg.Layout()); // the book is laid out again when shown
            break;
        case Setting::kTextDarkness:
        case Setting::kTextContrast:
        case Setting::kTextSmooth:
            reader_.SetTone(cfg.TextDarkness(), cfg.TextContrast(), cfg.TextSmooth());
            break;
        case Setting::kWakeKeys: {
            constexpr unsigned kVolumeKeys = METALIO_WAKE_KEY_VOL_UP | METALIO_WAKE_KEY_VOL_DOWN;
            constexpr unsigned kBootKey = METALIO_WAKE_KEY_BOOT;
            metalio_standby_set_wake_keys((cfg.WakeOnVolumeKeys() ? kVolumeKeys : 0u) | (cfg.WakeOnBootKey() ? kBootKey : 0u));
            break;
        }
        case Setting::kWifiTxPower:
            Wifi::Get().ApplyTxPower(); // the radio on now; later starts apply it themselves
            break;
        default: // standby and power-off times are read when used
            break;
        }
    }

    void StartUsb() {
        // Nothing may write to the card once the PC has it (also opened from the quick
        // panel over a book, sending books or Desk): the reading time and the game's
        // credit saved now, Desk's fetch finished, the book server and Wi-Fi stopped.
        stats_.Pause();
        if (sd_ok_) pokemon_reading_.Suspend(static_cast<uint32_t>(esp_timer_get_time() / 1000));
        was_reading_ = false;
        WaitDeskFetch();
        server_.Stop();
        Wifi::Get().Stop();
        net_after_ = nullptr;
        net_cancel_ = nullptr;
        UpdateStatusLine();
        mode_ = Mode::Usb;
        if (!usb_.Start()) ESP_LOGW(TAG, "USB drive not started");
    }

    void StopUsb() {
        if (!usb_.Stop()) { // the PC still has the card: stay here, nothing may touch it yet
            DrawBanner("Máy tính vẫn đang dùng thẻ. Hãy tháo ổ đĩa (Eject) rồi chạm Xong lần nữa.");
            return;
        }
        const bool had_card = sd_ok_;
        sd_ok_ = metalio_sd_mounted();
        if (sd_ok_) pokemon::initPokemonStorage(METALIO_SD_MOUNT); // the PC may have changed the game's saves
        if (sd_ok_ && !had_card) {
            // A card put in after boot: taking it back for the drive mounted it, so
            // ShowLibrary's late mount never runs. What Start reads from the card, read
            // now (else the stats saved next would replace its history).
            stats_.Load();
            reader_.SetLayout(Settings::Get().Layout());
        }
        library_.Scan(sd_ok_); // the PC may have added or removed books
        SdFonts::Get().Scan(); // fonts or dictionaries too
        dict_.Scan();
        mode_ = Mode::Library;
        library_.Show();
    }

    // `auto_sync` false: the caller syncs by hand next (the library's "Đồng bộ
    // vị trí"), so not twice over the network.
    bool OpenBook(const std::string& path, bool auto_sync = true) {
        if (path.empty() || !book_.Open(path, [this](const std::string& title) { ShowPreparing(title); })) {
            return false;
        }
        if (!path.empty()) SaveLastBookPath(path);
        highlights_.Load(path, &book_);
        bookmarks_.Load(path, &book_);
        reader_.SetBookmarks(&bookmarks_);
        UpdateSyncButton();
        mode_ = Mode::Reader;
        reader_.SetHighlights(&highlights_);
        reader_.Open(&book_);
        reader_.Show(METALIO_REFRESH_CLEAN);
        if (auto_sync && AutoSyncOn()) SyncBook(false); // the server's place first (asks, or the smart choice)
        // The cover for the library's grid, once per book.
        struct stat st = {};
        if (!path.empty() && stat(Thumbnail::PathFor(path).c_str(), &st) != 0) {
            const Thumbnail thumb = reader_.MakeThumbnail(150, 212);
            if (thumb.w > 0 && !thumb.Save(path)) ESP_LOGW(TAG, "cover thumbnail not saved");
        }
        return true;
    }

    static constexpr uint32_t kSliceMs = 60 * 1000; // vendor: at most 60 s per light-sleep slice

    void ApplyLight() {
        const Settings& cfg = Settings::Get();
        Frontlight& fl = Frontlight::GetInstance();
        if (light_on_) {
            fl.SetWarmth(static_cast<uint8_t>(cfg.LightWarmth()));
        } else {
            fl.SetCct(FrontlightCct::kOff);
        }
        fl.SetBrightness(light_on_ ? cfg.LightLevel() : 0);
        Settings::Get().SetLightWasOn(light_on_); // kept for the next start (written only on a change)
    }

    // A band over the bottom of whatever is on screen (the page stays visible).
    void DrawBanner(const char* text) {
        constexpr int kH = 96;
        const int y = METALIO_LOGICAL_H - kH;
        metalio_panel_fill_rect(0, y, METALIO_LOGICAL_W, kH, 15);
        metalio_panel_fill_rect(0, y, METALIO_LOGICAL_W, 3, 0);
        ui_.DrawLine(text, (METALIO_LOGICAL_W - ui_.MeasureLine(text)) / 2, y + kH / 2 + ui_.Ascender() / 2);
        metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, y, METALIO_LOGICAL_W, kH);
    }

    void RedrawCurrent() {
        switch (mode_) {
        case Mode::Reader:
            reader_.Show(METALIO_REFRESH_GRAY);
            break;
        case Mode::Toc:
            toc_.Show();
            break;
        case Mode::Highlights:
            highlights_view_.Show();
            break;
        case Mode::NoteEdit:
            note_editor_.Show();
            break;
        case Mode::Settings:
            settings_.Show();
            break;
        case Mode::Clock:
            clock_.Show();
            break;
        case Mode::Stats:
            stats_view_.Show(stats_);
            break;
        case Mode::Wifi:
            ShowWifiList();
            break;
        case Mode::Transfer:
            ShowTransferScreen();
            break;
        case Mode::AiSettings:
            ai_settings_.Show();
            break;
        case Mode::AiPaste:
            ai_settings_.ShowPaste(Wifi::Get().SavedSsid(), ai_paste_url_, server_.AiReceived());
            break;
        case Mode::Kosync:
            ShowKosync();
            break;
        case Mode::Opds:
            opds_list_.Show();
            break;
        case Mode::OpdsBook:
            ShowOpdsBook();
            break;
        case Mode::Today:
            ShowToday();
            break;
        case Mode::Explore:
            ShowExplore();
            break;
        case Mode::Pokemon:
            pokemon_app_.Redraw();
            break;
        case Mode::Apps:
            apps_app_.Redraw();
            break;
        case Mode::Desk:
            ShowDesk();
            break;
        case Mode::Update:
            ShowUpdate();
            break;
        case Mode::Files:
            files_.Show();
            break;
        case Mode::SyncChoice: // under the quick panel; the choice is not kept: the page, Wi-Fi off
            LeaveSync();
            break;
        case Mode::Game: // woken from standby inside the game: it draws itself (gb_app.cc)
            break;
        default:
            ShowLibrary();
            break;
        }
    }

    // One more line on the sleep screen: today's reading (and the goal).
    std::string SleepExtraLine() const {
        const ReadingStats::Day today = stats_.Today();
        if (today.date == 0) return std::string();
        std::string line = "Hôm nay đọc " + ReadingStats::Minutes(today.seconds);
        const int goal = Settings::Get().DailyGoalSeconds();
        if (goal > 0) line += " / " + ReadingStats::Minutes(static_cast<uint32_t>(goal));
        return line;
    }

    void Standby() {
        const char* kResting = Settings::Get().WakeOnVolumeKeys() ? "Đang nghỉ · bấm nút nguồn hoặc âm lượng để tiếp tục"
                                                                 : "Đang nghỉ · bấm nút nguồn để tiếp tục";
        ESP_LOGI(TAG, "idle: standby");
        stats_.Pause(); // the time until now is saved; standby does not count
        WaitDeskFetch(); // its Wi-Fi goes off below
        server_.Stop(); // no radio in standby
        // The screen under the quick panel first: it is the one the checks below are about.
        if (mode_ == Mode::Quick) mode_ = quick_under_;
        if (mode_ == Mode::Apps) apps_app_.Suspend(); // a link closes before Wi-Fi goes off below
        if (mode_ == Mode::Reader || mode_ == Mode::Toc || mode_ == Mode::Highlights) {
            PushQuietly(); // automatic sync: the place before sleeping
        }
        Wifi::Get().Stop();
        UpdateStatusLine();
        if (mode_ == Mode::Transfer || mode_ == Mode::Wifi) mode_ = Mode::Library; // woken: the library, Wi-Fi off
        net_after_ = nullptr;
        net_cancel_ = nullptr;
        if (mode_ == Mode::SyncChoice) mode_ = Mode::Reader;
        if (mode_ == Mode::LibHold) mode_ = Mode::Library;
        if (sd_ok_) pokemon_reading_.Suspend(static_cast<uint32_t>(esp_timer_get_time() / 1000)); // save the credited minutes
        was_reading_ = false;
        const bool in_book = mode_ == Mode::Reader || mode_ == Mode::Toc || mode_ == Mode::Highlights;
        // Decided before the accelerometer is parked. Desk on screen when the idle
        // time ran out stays as the resting face too, whatever "Hiện Desk khi nghỉ" says.
        const bool desk_face = DeskOnRest() || (mode_ == Mode::Desk && MetalioRtc_TimeValid());
        if (desk_face) {
            // Desk while resting: the main page, a new minute after each slice.
            desk_.SetPage(DeskView::Page::kMain);
            desk_.Show(DeskData(), DeskRotation());
        } else if (Settings::Get().SleepScreenMode() == SleepScreen::kOffLike) {
            ShowOffScreen(false); // as when powered off, saying it rests
        } else if (in_book && Settings::Get().SleepScreenMode() == SleepScreen::kCover) {
            reader_.ShowSleepScreen(SleepExtraLine());
        } else {
            DrawBanner(kResting);
        }
        if (metalio_standby_enter() != ESP_OK) {
            RedrawCurrent();
            NoteActivity();
            return;
        }
        int64_t slept = 0;
        int woke_by = kPower; // the key that ended standby
        bool power_off_tried = false;
        bool power_stuck_logged = false;
        while (true) {
            metalio_wake_t why = METALIO_WAKE_OTHER;
            const int64_t t0 = esp_timer_get_time();
            // A power key already down before the slice and still down after it is
            // stuck (in a bag, a case): it does not wake us (Tenor Reader 1.0.4).
            const bool held_before = MetalioKeys_IsDown(kPower);
            const esp_err_t err = metalio_standby_sleep(desk_face ? MsToNextMinute() : kSliceMs, &why);
            if (why == METALIO_WAKE_POWER_KEY && held_before && MetalioKeys_IsDown(kPower)) {
                if (!power_stuck_logged) ESP_LOGW(TAG, "standby: power key held through a slice: stuck, sleeping on");
                power_stuck_logged = true;
                why = METALIO_WAKE_TIMER;
            }
            slept += esp_timer_get_time() - t0;
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "standby slice failed: %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(1000)); // stay parked and try again
            }
            if (why == METALIO_WAKE_POWER_KEY) break;
            if (why == METALIO_WAKE_SIDE_KEY) { // a volume key or BOOT chosen in "Đánh thức bằng"
                woke_by = metalio_standby_wake_key();
                ESP_LOGI(TAG, "standby: woken by key %d", woke_by);
                break;
            }
            if (desk_face && why == METALIO_WAKE_TIMER) {
                // The next minute on the face (and the weather when due), then rest again.
                if (metalio_standby_exit() == ESP_OK) {
                    bool weather = false, pc = false;
                    if (DeskDue(&weather, &pc)) {
                        NoteDeskResult(DeskService::Get().FetchNow(weather, pc));
                        if (pc) desk_pc_at_ = esp_timer_get_time();
                        if (Wifi::Get().Connected()) Wifi::Get().Stop();
                        desk_.Show(DeskData(), desk_.Rotation());
                    } else {
                        desk_.Tick(DeskData());
                    }
                }
                if (metalio_standby_enter() != ESP_OK) break;
                if (metalio_battery().charging) continue; // on the charger it never powers off
            }
            // Desk's resting face is a clock: it never powers off on time, only
            // when the battery is nearly empty (the charger's own cut-off follows).
            const metalio_battery_t bat = metalio_battery();
            const bool power_off_due = desk_face ? (!bat.charging && bat.level >= 0 && bat.level <= 5)
                                                 : slept >= Settings::Get().PowerOffAfterUs();
            if (power_off_due && !power_off_tried) {
                power_off_tried = true;
                ESP_LOGW(TAG, "standby for %lld min: power off", static_cast<long long>(slept / 60000000));
                metalio_standby_exit();
                ShowPoweredOff();
                metalio_bsp_power_off_pulse();
                vTaskDelay(pdMS_TO_TICKS(3000));
                // Still running (for example on USB power): keep resting. Desk's face
                // whole again, as its minute ticks below redraw only the clock.
                if (desk_face) desk_.Show(DeskData(), desk_.Rotation());
                else if (Settings::Get().SleepScreenMode() == SleepScreen::kOffLike) ShowOffScreen(false);
                else DrawBanner(kResting);
                if (metalio_standby_enter() != ESP_OK) break;
            }
        }
        metalio_standby_exit();
        // The press that woke us must not also switch the frontlight, turn a
        // page or go back: wait for its release (up to 3 s), then let it go.
        for (int i = 0; i < 150 && MetalioKeys_IsDown(woke_by); ++i) vTaskDelay(pdMS_TO_TICKS(20));
        while (MetalioKeys_TakeEdge()) {
        }
        vTaskDelay(pdMS_TO_TICKS(60));
        MetalioKeys_TakePowerClick();
        MetalioAccel_SetAppTracking(true);
        ESP_LOGI(TAG, "standby: awake after %lld s", static_cast<long long>(slept / 1000000));
        if (light_on_) ApplyLight();
        RedrawCurrent();
        NoteActivity();
    }

    // The screen left when the device powers off (by itself after a long
    // rest, or the power key held): what "Khi tắt máy hiện" chose, so the
    // panel shows the device is off rather than the last screen. The whole
    // panel is cleared and flashed first, so nothing of the screen before
    // stays as a ghost (Tenor Reader 1.0.9).
    void ShowPoweredOff() { ShowOffScreen(true); }

    // That screen; `off` false says the device rests (standby set to "Như khi tắt").
    void ShowOffScreen(bool off) {
        const int rotation = metalio_panel_rotation();
        metalio_panel_set_rotation(0);
        DrawOffScreen(off);
        metalio_panel_refresh(off ? METALIO_REFRESH_CLEAN : METALIO_REFRESH_FULL);
        metalio_panel_set_rotation(rotation);
    }

    // Settings › "Xem thử màn hình tắt": the off screen until a touch or a key (at most a minute).
    void PreviewOffScreen() {
        ShowPoweredOff();
        metalio_touch_point_t p;
        while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10)); // the tap that asked
        const int64_t until = esp_timer_get_time() + 60LL * 1000 * 1000;
        while (esp_timer_get_time() < until) {
            if (metalio_touch_read(&p)) {
                while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10));
                break;
            }
            if (MetalioKeys_IsDown(kBoot) || MetalioKeys_IsDown(kVolUp) || MetalioKeys_IsDown(kVolDown)) {
                while (MetalioKeys_IsDown(kBoot) || MetalioKeys_IsDown(kVolUp) || MetalioKeys_IsDown(kVolDown)) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                break;
            }
            if (MetalioKeys_TakePowerClick()) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        metalio_touch_read(&p); // a replayed release
        MetalioKeys_TakeEdge();
        NoteActivity();
        settings_.Show();
    }

    // The off (or resting) screen in the framebuffer at rotation 0, no refresh.
    void DrawOffScreen(bool off) {
        const Settings& cfg = Settings::Get();
        const char* title = off ? "Máy đã tắt" : "Đang nghỉ";
        const char* hint = off ? "Giữ nút nguồn để bật lại" : "Bấm nút nguồn để tiếp tục";
        const int cx = ui::kW / 2, cy = ui::kH / 2;
        metalio_panel_clear();
        switch (cfg.OffScreenMode()) {
        case OffScreen::kImage:
        case OffScreen::kRandom: {
            const std::string name =
                sd_ok_ ? sleep_image::Pick(cfg.OffScreenMode() == OffScreen::kRandom, cfg.SleepImage()) : std::string();
            if (!name.empty() && sleep_image::Draw(name, 0, 0, ui::kW, ui::kH)) return;
            metalio_panel_clear(); // no picture: the words, and why
            ui::TextCenter(UiSize::kCaption, "Không có ảnh trong thư mục " + cfg.SleepDir(), cx, ui::kH - 60, ui::kInk2);
            break;
        }
        case OffScreen::kCover:
            if (DrawOffCover(off)) return;
            metalio_panel_clear();
            break;
        case OffScreen::kStats:
            DrawOffStats(title, hint);
            return;
        case OffScreen::kDark:
            metalio_panel_fill_rect(0, 0, ui::kW, ui::kH, ui::kBlack);
            ui::DrawIcon(ui::Icon::kMoon, cx - 48, cy - 200, 96, ui::kWhite, ui::kBlack);
            ui::TextCenter(UiSize::kTitle, title, cx, cy - 10, ui::kWhite, ui::kBlack);
            ui::TextCenter(UiSize::kSmall, hint, cx, cy + 50, ui::kTrack, ui::kBlack);
            return;
        case OffScreen::kBlank:
            return;
        case OffScreen::kText:
            break;
        }
        ui::DrawIcon(ui::Icon::kMoon, cx - 48, cy - 200, 96, ui::kBlack);
        ui::TextCenter(UiSize::kTitle, title, cx, cy - 10);
        ui::TextCenter(UiSize::kSmall, hint, cx, cy + 50, ui::kInk2);
    }

    // The book being read: the reader's sleep screen in a book, else the
    // last book's EPUB cover. False when there is none.
    bool DrawOffCover(bool off) {
        const char* line = off ? "Máy đã tắt · giữ nút nguồn để bật lại" : "Đang nghỉ · bấm nút nguồn để tiếp tục";
        const bool in_book = mode_ == Mode::Reader || mode_ == Mode::Toc || mode_ == Mode::Highlights;
        if (in_book && reader_.HasBook()) {
            reader_.ShowSleepScreen(SleepExtraLine(), line, false);
            return true;
        }
        if (!sd_ok_) return false;
        const std::string path = LoadLastBookPath();
        if (path.size() < 5 || path.compare(path.size() - 5, 5, ".epub") != 0) return false;
        constexpr int kAreaX = 72, kAreaY = 72, kAreaW = ui::kW - 2 * kAreaX, kAreaH = 900;
        const Thumbnail cover = Thumbnail::FromEpub(path, kAreaW, kAreaH);
        if (cover.w <= 0) return false;
        const int x = kAreaX + (kAreaW - cover.w) / 2, y = kAreaY + (kAreaH - cover.h) / 2;
        cover.Draw(x, y);
        ui::Frame({x - 12, y - 12, cover.w + 24, cover.h + 24}, 2, ui::kBlack);
        const std::string extra = SleepExtraLine();
        if (!extra.empty()) ui::TextCenter(UiSize::kBody, extra, ui::kW / 2, kAreaY + kAreaH + 80);
        ui::TextCenter(UiSize::kSmall, line, ui::kW / 2, ui::kH - 50, ui::kInk2);
        return true;
    }

    // Reading stats: today against the goal, the streak, this month, the last 7 days.
    void DrawOffStats(const char* title, const char* hint) {
        const int cx = ui::kW / 2;
        constexpr int kPadX = 56;
        ui::DrawIcon(ui::Icon::kMoon, cx - 36, 70, 72, ui::kBlack);
        ui::TextCenter(UiSize::kTitle, title, cx, 200);
        const ReadingStats::Day today = stats_.Today();
        if (today.date == 0) {
            ui::TextCenter(UiSize::kBody, "Đặt ngày giờ để có thống kê đọc", cx, ui::kH / 2, ui::kInk2);
        } else {
            ui::TextCenter(UiSize::kCaption, "HÔM NAY ĐỌC", cx, 290, ui::kInk2);
            ui::TextCenter(UiSize::kHuge, ReadingStats::Minutes(today.seconds), cx, 370);
            const int goal = Settings::Get().DailyGoalSeconds();
            if (goal > 0) {
                const int pct = std::min(100, static_cast<int>(static_cast<int64_t>(today.seconds) * 100 / goal));
                const int bw = ui::kW - 2 * kPadX;
                ui::Frame({kPadX, 400, bw, 20}, 2, ui::kBlack);
                metalio_panel_fill_rect(kPadX, 400, bw * pct / 100, 20, ui::kBlack);
                ui::TextCenter(UiSize::kSmall, "Mục tiêu " + ReadingStats::Minutes(static_cast<uint32_t>(goal)) + " · " +
                                                   std::to_string(pct) + "%",
                               cx, 460, ui::kInk2);
            }
            // Streak and month side by side.
            const int streak = stats_.Streak(60);
            ui::TextCenter(UiSize::kCaption, "CHUỖI NGÀY", ui::kW / 4, 540, ui::kInk2);
            ui::TextCenter(UiSize::kLargeBold, std::to_string(streak) + " ngày", ui::kW / 4, 590);
            ui::TextCenter(UiSize::kCaption, "THÁNG NÀY", ui::kW * 3 / 4, 540, ui::kInk2);
            ui::TextCenter(UiSize::kLargeBold, ReadingStats::Minutes(stats_.MonthSeconds()), ui::kW * 3 / 4, 590);
            // The last 7 days, today at the right.
            constexpr int kChartTop = 660, kChartH = 220;
            const int slot = (ui::kW - 2 * kPadX) / 7;
            uint32_t most = 60;
            for (int d = 0; d < 7; ++d) most = std::max(most, stats_.DayBefore(d).seconds);
            for (int d = 0; d < 7; ++d) {
                const ReadingStats::Day day = stats_.DayBefore(6 - d);
                const int bh = static_cast<int>(static_cast<int64_t>(day.seconds) * kChartH / most);
                const int x = kPadX + d * slot + slot / 4;
                metalio_panel_fill_rect(x, kChartTop + kChartH - bh, slot / 2, bh, d == 6 ? ui::kBlack : ui::kInk3);
                ui::TextCenter(UiSize::kCaption, day.date ? std::to_string(day.date % 100) : "", x + slot / 4,
                               kChartTop + kChartH + 36, ui::kInk2);
            }
            ui::HLine(kPadX, kChartTop + kChartH, ui::kW - 2 * kPadX, 2, ui::kBlack);
        }
        // The book on screen, its progress.
        const bool in_book = mode_ == Mode::Reader || mode_ == Mode::Toc || mode_ == Mode::Highlights;
        if (in_book && reader_.HasBook()) {
            const std::string name = EllipsizeLine(ui::Face(UiSize::kBody), book_.Title(), ui::kW - 2 * kPadX);
            ui::TextCenter(UiSize::kBody, name, cx, 1010);
            ui::TextCenter(UiSize::kSmall, "Đã đọc " + std::to_string(reader_.ProgressPercent()) + "%", cx, 1050, ui::kInk2);
        }
        const metalio_battery_t battery = metalio_battery();
        std::string foot = hint;
        if (battery.level >= 0) foot += " · pin " + std::to_string(battery.level) + "%";
        ui::HLine(kPadX, ui::kH - 100, ui::kW - 2 * kPadX, 1, ui::kRule);
        ui::TextCenter(UiSize::kSmall, foot, cx, ui::kH - 50, ui::kInk2);
    }

    // Shown while a book is converted to the card the first time it is opened.
    void ShowPreparing(const std::string& title) {
        constexpr int kMarginX = 40;
        metalio_panel_clear();
        ui_.DrawLine("Đang chuẩn bị sách…", kMarginX, 84);
        metalio_panel_fill_rect(kMarginX, 114, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);
        PageStyle style;
        style.justify = false;
        style.first_line_indent = 0;
        style.paragraph_gap = 24;
        const std::string body = title +
                                 "\nLần đầu mở, sách được chuyển sang dạng đọc nhanh trên thẻ nhớ. Sách lớn có thể "
                                 "mất nửa phút; những lần sau sách mở ngay.";
        ui_.DrawPage(body, 0, {kMarginX, 160, METALIO_LOGICAL_W - 2 * kMarginX, 600}, style);
        metalio_panel_refresh(METALIO_REFRESH_FULL);
    }

    void ShowLibrary() {
        mode_ = Mode::Library;
        tab_ = ui::Tab::kLibrary;
        if (!sd_ok_) {
            sd_ok_ = MountSd(); // the card may have been inserted since boot
            if (sd_ok_) { // what Start reads from the card (else the stats saved next would replace its history)
                stats_.Load();
                dict_.Scan();
                SdFonts::Get().Scan();
                reader_.SetLayout(Settings::Get().Layout());
            }
            library_.Scan(sd_ok_);
        }
        RescanAfterFiles();
        UpdateStatusLine();
        library_.RefreshProgress();
        library_.SetLastBook(LoadLastBookPath(), LoadLastChapter());
        library_.SetTodayLine(TodayLine());
        library_.Show();
    }

    // ---- The tabs (design A+) ----
    bool OnTabScreen() const {
        return mode_ == Mode::Library || mode_ == Mode::Today || mode_ == Mode::Explore || mode_ == Mode::Settings;
    }

    void GoTab(ui::Tab tab) {
        switch (tab) {
        case ui::Tab::kToday: ShowToday(); break;
        case ui::Tab::kLibrary: ShowLibrary(); break;
        case ui::Tab::kExplore: ShowExplore(); break;
        case ui::Tab::kSettings:
            if (mode_ == Mode::Settings) settings_.ShowTop(); // the tab again: its first level
            else ShowSettings();
            break;
        case ui::Tab::kNone: break;
        }
    }

    // The status line's Wi-Fi word.
    void UpdateStatusLine() {
        ui::SetWifiState(Wifi::Get().HotspotOn() ? "Wi-Fi của máy" : (Wifi::Get().Connected() ? "Wi-Fi" : ""));
    }

    static std::string ClockText() {
        if (!MetalioRtc_TimeValid()) return "Chưa đặt";
        const time_t now = time(nullptr);
        struct tm t = {};
        localtime_r(&now, &t);
        char buf[32];
        snprintf(buf, sizeof(buf), "%02d:%02d %d/%d", t.tm_hour, t.tm_min, t.tm_mday, t.tm_mon + 1);
        return buf;
    }

    // "Hôm nay 25/30 phút · chuỗi 6 ngày" (empty without the clock).
    std::string TodayLine() const {
        const ReadingStats::Day today = stats_.Today();
        if (today.date == 0) return {};
        std::string line = "Hôm nay " + std::to_string(today.seconds / 60);
        const int goal = Settings::Get().DailyGoalSeconds();
        if (goal > 0) line += "/" + std::to_string(goal / 60);
        line += " phút";
        const int streak = stats_.Streak(60);
        if (streak > 1) line += " · chuỗi " + std::to_string(streak) + " ngày";
        return line;
    }

    // Leaving a book: where it was left, for the "Đọc tiếp" cards.
    void LeaveBook() {
        if (!book_.Path().empty()) SaveLastChapter(ChapterAt(reader_.Position()));
    }

    // The file manager may have deleted, renamed or moved books, fonts or
    // dictionaries: the library (and Hôm nay's book, looked up in it) read again.
    void RescanAfterFiles() {
        if (!files_visited_) return;
        files_visited_ = false;
        library_.Scan(sd_ok_);
        SdFonts::Get().Scan();
        dict_.Scan();
    }

    void ShowToday() {
        mode_ = Mode::Today;
        tab_ = ui::Tab::kToday;
        RescanAfterFiles();
        UpdateStatusLine();
        HomeView::Data d;
        d.book_path = LoadLastBookPath();
        if (!d.book_path.empty()) {
            library_.RefreshProgress();
            d.book_title = library_.TitleOf(d.book_path);
            if (d.book_title.empty()) d.book_path.clear(); // no longer on the card
            d.chapter = LoadLastChapter();
            d.progress = library_.ProgressOf(d.book_path);
            const std::string path = d.book_path;
            d.draw_cover = [this, path](int x, int y, int w, int h) { library_.DrawCoverOf(path, x, y, w, h); };
        }
        const ReadingStats::Day today = stats_.Today();
        d.today_sec = today.seconds;
        d.goal_sec = static_cast<uint32_t>(Settings::Get().DailyGoalSeconds());
        d.streak = stats_.Streak(60);
        for (int i = 0; i < 7; ++i) d.week_sec[i] = stats_.DayBefore(6 - i).seconds;
        const PokemonApp::HomeInfo pk = PokemonApp::Home(sd_ok_); // the companion card, when turned on
        d.pokemon = pk.show;
        d.pokemon_species = pk.species;
        d.pokemon_name = pk.name;
        d.pokemon_notice = pk.notice;
        d.pokemon_level = pk.level;
        d.pokemon_hp = pk.hp;
        d.pokemon_max_hp = pk.max_hp;
        home_.Show(d);
    }

    void OnTodayTouch(const metalio_touch_point_t& p, Gesture g) {
        if (g != Gesture::kTap) return;
        switch (home_.Hit(p.start_x, p.start_y)) {
        case HomeView::Item::kContinue: {
            const std::string path = LoadLastBookPath();
            if (!path.empty() && !OpenBook(path)) ShowToday();
            break;
        }
        case HomeView::Item::kTask:
            home_.ToggleTask(home_.Task());
            break;
        case HomeView::Item::kStats:
            mode_ = Mode::Stats;
            stats_view_.Show(stats_);
            break;
        case HomeView::Item::kWeather:
            ShowDesk(); // fetches the weather when it is due
            break;
        case HomeView::Item::kPokemon: // the companion card: the game, and back here after
            if (!sd_ok_) break;
            pokemon_from_today_ = true;
            mode_ = Mode::Pokemon;
            pokemon_app_.Open();
            break;
        default:
            break;
        }
    }

    void ShowExplore() {
        mode_ = Mode::Explore;
        tab_ = ui::Tab::kExplore;
        UpdateStatusLine();
        const KoSync& ks = KoSync::Get();
        const ReadingStats::Day today = stats_.Today();
        std::string stats = today.date ? "Hôm nay " + ReadingStats::Minutes(today.seconds) : "Cần đặt giờ để đếm";
        const int streak = stats_.Streak(60);
        if (streak > 1) stats += " · chuỗi " + std::to_string(streak) + " ngày";
        explore_.Show(ks.Configured() ? "Đã đăng nhập: " + ks.User() : "Chưa đăng nhập", stats, PokemonApp::ExploreNote(sd_ok_));
    }

    void OnExploreTouch(const metalio_touch_point_t& p, Gesture g) {
        if (explore_.Arranging()) {
            if (g != Gesture::kTap && g != Gesture::kLongPress) return;
            if (explore_.ArrangeTouch(p.start_x, p.start_y) == ExploreView::Arrange::kDone) ShowExplore();
            return;
        }
        if (g == Gesture::kLongPress && p.start_y < ui::kTabBarY) { // held: arranging, the app under the finger picked
            const ExploreView::Item held = explore_.Hit(p.start_x, p.start_y);
            if (held != ExploreView::Item::kSwitchView) explore_.StartArrange(held);
            return;
        }
        if (g != Gesture::kTap) return;
        switch (explore_.Hit(p.start_x, p.start_y)) {
        case ExploreView::Item::kSwitchView:
            explore_.SwitchView();
            ShowExplore();
            break;
        case ExploreView::Item::kFiles:
            ShowFiles();
            break;
        case ExploreView::Item::kOpds:
            net_from_ = NetFrom::Explore;
            ShowCatalogs();
            break;
        case ExploreView::Item::kSend:
            StartTransfer();
            break;
        case ExploreView::Item::kUsb:
            StartUsb();
            break;
        case ExploreView::Item::kSync:
            net_from_ = NetFrom::Explore;
            ko_status_.clear();
            ShowKosync();
            break;
        case ExploreView::Item::kStats:
            mode_ = Mode::Stats;
            stats_view_.Show(stats_);
            break;
        case ExploreView::Item::kDesk:
            ShowDesk();
            break;
        case ExploreView::Item::kPokemon:
            if (!sd_ok_) break;
            pokemon_from_today_ = false;
            mode_ = Mode::Pokemon;
            pokemon_app_.Open();
            break;
        case ExploreView::Item::kApps:
            if (!sd_ok_) {
                DrawBanner("Cần thẻ nhớ: ứng dụng nằm trên thẻ");
                break;
            }
            mode_ = Mode::Apps;
            apps_app_.Open();
            break;
        case ExploreView::Item::kAssistant:
            OpenAssistant(false);
            break;
        case ExploreView::Item::kGameBoy: {
            if (!sd_ok_) {
                DrawBanner("Cần thẻ nhớ: trò chơi nằm trong thư mục games trên thẻ");
                break;
            }
            // Until the user leaves; standby, the power key and power off go
            // through GbHost meanwhile (the .sav is written first).
            mode_ = Mode::Game;
            const GbApp::Exit exit = gb_app_.Run(sd_ok_);
            mode_ = Mode::Explore;
            NoteActivity();
            if (exit == GbApp::Exit::kHome) GoTab(ui::Tab::kToday);
            else ShowExplore();
            break;
        }
        case ExploreView::Item::kRecorder: {
            // Until the user leaves, or it was left idle for the standby time: then
            // the activity stays as old as it is, and MaybeStandby rests at once.
            const bool idle = recorder_.Run(sd_ok_);
            if (!idle) NoteActivity();
            ShowExplore();
            break;
        }
        case ExploreView::Item::kNone:
            break;
        }
    }

    void OnLibraryTouch(const metalio_touch_point_t& p, Gesture g) {
        switch (g) {
        case Gesture::kSwipeLeft:
            library_.Page(1);
            return;
        case Gesture::kSwipeRight:
            library_.Page(-1);
            return;
        case Gesture::kLongPress:
            if (const std::string* path = library_.Hit(p.start_x, p.start_y)) {
                mode_ = Mode::LibHold;
                library_.ShowHold(*path, KoSync::Get().Configured());
            }
            return;
        case Gesture::kTap:
            break;
        default:
            return;
        }
        if (library_.TouchControls(p.start_x, p.start_y)) return;
        if (library_.HitSearch(p.start_x, p.start_y)) {
            StartTyping(Typing::LibrarySearch, "Tìm sách", "Gõ một phần tên sách", "", "Tìm ›", true);
        } else if (library_.HitContinue(p.start_x, p.start_y)) {
            if (!OpenBook(library_.LastBook())) ShowLibrary();
        } else if (const std::string* path = library_.Hit(p.start_x, p.start_y)) {
            if (!OpenBook(*path)) ShowLibrary();
        }
    }

    void OnHoldTouch(const metalio_touch_point_t& p, Gesture g) {
        if (g == Gesture::kSwipeDown) {
            ShowLibrary();
            return;
        }
        if (g != Gesture::kTap) return;
        const std::string path = library_.HeldBook();
        switch (library_.HitHold(p.start_x, p.start_y)) {
        case LibraryView::HoldAction::kNone:
            break;
        case LibraryView::HoldAction::kClose:
            ShowLibrary();
            break;
        case LibraryView::HoldAction::kRead:
            if (!OpenBook(path)) ShowLibrary();
            break;
        case LibraryView::HoldAction::kToggleRead:
            SetBookProgress(path, library_.ProgressOf(path) >= 980 ? -1 : 1000);
            ShowLibrary();
            break;
        case LibraryView::HoldAction::kSync:
            if (OpenBook(path, false)) SyncBook(); // one sync, by hand (asks for Wi-Fi if none)
            else ShowLibrary();
            break;
        case LibraryView::HoldAction::kConvertAgain:
            if (book_.Path() == path) book_ = TxtBook(); // not open while its files go
            ClearBookCache(path);
            ShowLibrary();
            DrawBanner("Sách sẽ được chuyển lại khi mở.");
            break;
        case LibraryView::HoldAction::kDelete:
            if (book_.Path() == path) book_ = TxtBook();
            ClearBookCache(path);
            SetBookProgress(path, -1);
            remove(Thumbnail::PathFor(path).c_str());
            if (remove(path.c_str()) != 0) {
                ShowLibrary();
                DrawBanner("Không xoá được tệp.");
                break;
            }
            ESP_LOGI(TAG, "deleted %s", path.c_str());
            if (LoadLastBookPath() == path) SaveLastBookPath("");
            library_.Remove(path);
            ShowLibrary();
            break;
        }
    }

    // ---- Desk ----
    DeskView::Data DeskData() {
        DeskView::Data d;
        const std::string path = LoadLastBookPath();
        if (!path.empty()) {
            d.book_title = library_.TitleOf(path);
            d.progress = library_.ProgressOf(path);
        }
        const ReadingStats::Day today = stats_.Today();
        d.today_sec = today.seconds;
        d.goal_sec = static_cast<uint32_t>(Settings::Get().DailyGoalSeconds());
        d.tasks = HomeView::LoadTasks();
        d.note = desk_note_;
        return d;
    }

    // Portrait or landscape (1 or 3) from the setting, or from how the
    // device stands: flat or upright is portrait, on its side landscape.
    int DeskRotation() const {
        const int choice = Settings::Get().Index(Setting::kDeskOrient);
        if (choice == 1) { // portrait, either way up
            int gx = 0, gy = 0, gz = 0;
            return MetalioAccel_GetAppGravity(&gx, &gy, &gz) && gx < -400 ? 2 : 0;
        }
        int gx = 0, gy = 0, gz = 0;
        const bool known = MetalioAccel_GetAppGravity(&gx, &gy, &gz);
        int rotation = desk_.Rotation(); // flat or unclear: as it is
        if (choice == 2) {
            rotation = known && gy < 0 ? 3 : 1;
        } else if (known) {
            // y runs along the short side: about ±900 mg on its side; x is
            // the long side, +650..+935 mg standing upright; flat z ≈ -920
            // (owner's log of 28 November 2026).
            const int ax = std::abs(gx), ay = std::abs(gy);
            if (ay > 400 && ay * 2 > ax * 3) rotation = gy > 0 ? 1 : 3;
            else if (ax > 400 && ax * 2 > ay * 3) rotation = gx > 0 ? 0 : 2; // standing on its head: turned round
        }
        if (rotation != desk_.Rotation() || !known) {
            ESP_LOGI(TAG, "desk: gravity %d,%d,%d (%s) -> rotation %d", gx, gy, gz, known ? "fresh" : "none", rotation);
        }
        return rotation;
    }

    bool DeskOnRest() const {
        if (!MetalioRtc_TimeValid()) return false; // a clock without the time is no use
        switch (Settings::Get().Index(Setting::kDeskWhen)) {
        case 1: return metalio_battery().charging;
        case 2: return true;
        default: return false;
        }
    }

    static uint32_t MsToNextMinute() {
        const time_t now = time(nullptr);
        return static_cast<uint32_t>(60 - now % 60) * 1000 + 300;
    }

    void ShowDesk() {
        mode_ = Mode::Desk;
        desk_minute_ = time(nullptr) / 60;
        DeskFetchStart();
        desk_.Show(DeskData(), DeskRotation());
    }

    // What Desk should fetch now: the weather when due, the PC's numbers
    // every minute on the charger (Desk on screen) or with the weather.
    // Nothing in the quiet hours or within 5 minutes of a failure.
    bool DeskDue(bool* weather, bool* pc) const {
        const Settings& cfg = Settings::Get();
        const DeskService& ds = DeskService::Get();
        const time_t now = time(nullptr);
        struct tm t = {};
        localtime_r(&now, &t);
        if (MetalioRtc_TimeValid() && cfg.DeskQuietAt(t.tm_hour)) return false;
        const bool charging = metalio_battery().charging;
        const int64_t now_us = esp_timer_get_time();
        if (desk_failed_at_ != 0 && now_us - desk_failed_at_ < 5 * 60 * 1000000LL) return false;
        *weather = ds.WeatherDue(charging ? 10 : cfg.DeskWeatherMinutes());
        *pc = !ds.Agent().empty() && (charging ? now_us - desk_pc_at_ >= 55 * 1000000LL : *weather);
        return *weather || *pc;
    }

    // Start a fetch in the background when due (Desk stays usable meanwhile).
    void DeskFetchStart() {
        bool weather = false, pc = false;
        if (DeskService::Get().Busy() || !DeskDue(&weather, &pc)) return;
        if (!DeskService::Get().StartFetch(weather, pc)) return;
        if (pc) desk_pc_at_ = esp_timer_get_time();
        if (weather && !DeskService::Get().HasWeather()) desk_note_ = "Đang lấy thời tiết…";
    }

    // A finished fetch: its note, Wi-Fi left as found (kept on the charger
    // while Desk shows a PC agent), and Desk drawn again.
    void DeskFetchFinish() {
        DeskService::Result r;
        if (!DeskService::Get().TakeResult(&r)) return;
        NoteDeskResult(r);
        const bool keep = mode_ == Mode::Desk && metalio_battery().charging && !DeskService::Get().Agent().empty();
        if (r.joined && !keep) Wifi::Get().Stop();
        UpdateStatusLine();
        if (mode_ == Mode::Desk) desk_.Show(DeskData(), desk_.Rotation());
    }

    void NoteDeskResult(const DeskService::Result& r) {
        if (r.wifi_failed || (r.weather && !r.weather_ok)) {
            desk_note_ = (r.wifi_failed ? "Wi-Fi: " : "Thời tiết: ") + r.error;
            desk_failed_at_ = esp_timer_get_time();
        } else {
            desk_note_.clear();
            desk_failed_at_ = 0;
        }
    }

    // Another feature needs Wi-Fi: let a running Desk fetch end first.
    void WaitDeskFetch() {
        if (!DeskService::Get().Busy()) return;
        DrawBanner("Đang lấy thời tiết xong…");
        while (DeskService::Get().Busy()) vTaskDelay(pdMS_TO_TICKS(100));
        DeskService::Result r;
        if (DeskService::Get().TakeResult(&r)) NoteDeskResult(r); // Wi-Fi stays: the caller wants it
    }

    // Wi-Fi off from a screen a Desk fetch may still be running under (it
    // started on Desk and goes on after leaving it): Wifi is not thread-safe,
    // so the fetch ends first.
    void StopWifi() {
        WaitDeskFetch();
        Wifi::Get().Stop();
    }

    // Every pass of the main loop: the Pomodoro, and Desk's minute.
    void PollDesk() {
        desk::Pomodoro& pomodoro = DeskService::Get().Pomodoro();
        // "Hôm nay: N vòng" counts today only: clear it when the local date changes.
        if (MetalioRtc_TimeValid()) {
            const time_t t = time(nullptr);
            struct tm local = {};
            localtime_r(&t, &local);
            const int day = (local.tm_year + 1900) * 400 + local.tm_yday;
            if (pomodoro_day_ >= 0 && day != pomodoro_day_) pomodoro.newDay();
            pomodoro_day_ = day;
        }
        if (pomodoro.update(DeskService::Seconds()) == desk::Pomodoro::Event::PhaseEnded) {
            ESP_LOGI(TAG, "pomodoro: %s", desk::pomodoroPhaseLabel(pomodoro.phase()));
            for (int i = 0; i < 3; ++i) {
                MetalioVibe_Pulse();
                vTaskDelay(pdMS_TO_TICKS(250));
            }
            if (mode_ == Mode::Desk) desk_.Show(DeskData(), desk_.Rotation());
        }
        DeskFetchFinish();
        if (mode_ != Mode::Desk) return;
        // Turned on its side (or back): redraw the other way, after the
        // reading held for two checks (a hand moving it is not a turn).
        const int64_t now_us = esp_timer_get_time();
        if (now_us - desk_turn_check_ >= 1000 * 1000) {
            desk_turn_check_ = now_us;
            const int r = DeskRotation();
            if (r != desk_.Rotation() && r == desk_turn_seen_) {
                desk_.Show(DeskData(), r);
            }
            desk_turn_seen_ = r;
        }
        const int64_t minute = time(nullptr) / 60;
        if (minute == desk_minute_) return;
        desk_minute_ = minute;
        const bool was_busy = DeskService::Get().Busy();
        DeskFetchStart();
        if (!was_busy && DeskService::Get().Busy() && !desk_note_.empty()) desk_.Show(DeskData(), desk_.Rotation());
        else desk_.Tick(DeskData());
    }

    // ---- Firmware update ----
    // A new firmware is accepted once this boot drew its first screen, read
    // the card, has touch and ran 15 s (Tenor Reader 1.0.8's rule); one that
    // did not get there was rolled back by the bootloader: said once.
    void CheckNewFirmware() {
        if (pending_firmware_ && esp_timer_get_time() >= 15 * 1000000LL && sd_ok_ && metalio_bsp_status().touch) {
            pending_firmware_ = false;
            updater::MarkGood();
            DrawBanner(("Đã cập nhật lên " + updater::RunningVersion()).c_str());
        }
        if (!rolled_back_from_.empty()) {
            nvs_handle_t h;
            std::string said;
            if (nvs_open("update", NVS_READWRITE, &h) == ESP_OK) {
                char buf[40];
                size_t len = sizeof(buf);
                if (nvs_get_str(h, "badsaid", buf, &len) == ESP_OK) said = buf;
                if (said != rolled_back_from_) {
                    nvs_set_str(h, "badsaid", rolled_back_from_.c_str());
                    nvs_commit(h);
                }
                nvs_close(h);
            }
            if (said != rolled_back_from_) {
                ESP_LOGW(TAG, "firmware %s did not start properly: back on %s", rolled_back_from_.c_str(),
                         updater::RunningVersion().c_str());
                DrawBanner(("Bản " + rolled_back_from_ + " không chạy được, đã quay về bản cũ").c_str());
            }
            rolled_back_from_.clear();
        }
    }

    // Firmware files on the card, the chosen one marked; the download address; the log.
    void ShowUpdate() {
        mode_ = Mode::Update;
        update_images_ = updater::FindImages();
        if (update_images_.size() > 4) update_images_.resize(4);
        if (std::find(update_images_.begin(), update_images_.end(), update_selected_) == update_images_.end()) {
            // The file manager's choice is kept even out of these folders.
            if (!update_selected_.empty() && fileops::Extension(update_selected_) == ".bin") {
                update_images_.insert(update_images_.begin(), update_selected_);
                if (update_images_.size() > 4) update_images_.resize(4);
            } else {
                update_selected_ = update_images_.size() == 1 ? update_images_.front() : std::string();
            }
        }
        std::vector<PanelView::Row> rows = {{"Đang chạy", updater::RunningVersion() + " · " + updater::BuildDate()}};
        for (const std::string& path : update_images_) {
            struct stat st = {};
            stat(path.c_str(), &st);
            rows.push_back({(path == update_selected_ ? "● " : "○ ") + fileops::ToCardPath(path),
                            fileops::HumanSize(static_cast<uint64_t>(st.st_size))});
        }
        if (update_images_.empty()) rows.push_back({"Tệp .bin trên thẻ", "không có"});
        const std::string url = updater::Url();
        rows.push_back({"Địa chỉ tải", url.empty() ? std::string("(chạm để nhập)") : url});
        rows.push_back({"Lưu nhật ký vào thẻ", "chạm để lưu (gửi cho người sửa lỗi)"});
        panel_.Show("Cập nhật phần mềm", update_status_, rows,
                    "Chọn một tệp .bin trên thẻ (ở gốc, update hoặc firmware; hoặc chạm tệp trong Quản lý tệp), "
                    "hoặc nhập địa chỉ tải. Bản mới chỉ được giữ khi máy khởi động lên và chạy 15 giây; nếu không, "
                    "máy tự quay về bản đang chạy. Cần pin từ 30% hoặc cắm sạc.",
                    {"Cài tệp đã chọn", "Tải và cài"});
    }

    void OnUpdateTouch(const metalio_touch_point_t& p, Gesture g) {
        if (panel_.HitBack(p.start_x, p.start_y) || g == Gesture::kEdgeBack) {
            ShowSettings();
            return;
        }
        if (g != Gesture::kTap) return;
        const int row = panel_.HitRow(p.start_x, p.start_y);
        const int images = static_cast<int>(update_images_.size());
        const int first_after = 1 + std::max(images, 1); // the address row
        if (row >= 1 && row <= images) {
            update_selected_ = update_images_[row - 1];
            update_status_ = "Đã chọn " + fileops::ToCardPath(update_selected_) + ".";
            ShowUpdate();
            return;
        }
        if (row == first_after + 1) {
            const std::string name = logbook::SaveToCard();
            update_status_ = name.empty() ? "Không lưu được nhật ký (thẻ nhớ?)." : "Đã lưu " + name + " ở gốc thẻ nhớ.";
            ShowUpdate();
            return;
        }
        if (row == first_after) {
            StartTyping(Typing::UpdateUrl, "Địa chỉ tải firmware", "http(s)://…/inkdesk.bin", updater::Url(), "Lưu ›", true);
            return;
        }
        const int button = panel_.HitButton(p.start_x, p.start_y);
        if (button >= 0) UpdateAction(button);
    }

    // "Cài từ thẻ" (0) or "Tải và cài" (1).
    void UpdateAction(int button) {
        std::string error;
        if (!updater::BatteryOk(&error)) {
            update_status_ = error;
            ShowUpdate();
            return;
        }
        constexpr const char* kTitle = "Cập nhật phần mềm";
        if (button == 1) {
            const std::string url = updater::Url();
            if (url.empty()) {
                update_status_ = "Nhập địa chỉ tải trước.";
                ShowUpdate();
                return;
            }
            if (!EnsureOnline(kTitle, [this] { UpdateAction(1); }, [this] { ShowUpdate(); })) return;
            panel_.ShowBusy(kTitle, "Đang tải…");
            int shown = -1;
            const bool ok = HttpDownload(url, {}, updater::CardFile(), [&](size_t done, size_t total) {
                NoteActivity();
                const int pct = total ? static_cast<int>(done * 100 / total) : -1;
                // Every 10%, or every 256 KB without a length (not each 64 KB block: a refresh each).
                const int step = pct >= 0 ? pct / 10 : static_cast<int>(done / (256 * 1024));
                if (step == shown) return;
                shown = step;
                char t[48];
                if (pct >= 0) snprintf(t, sizeof(t), "Đang tải… %d%%", pct);
                else snprintf(t, sizeof(t), "Đang tải… %u KB", static_cast<unsigned>(done / 1024));
                panel_.UpdateBusy(t);
            }, &error);
            Wifi::Get().Stop();
            if (!ok) {
                update_status_ = "Không tải được: " + error;
                ShowUpdate();
                return;
            }
            update_selected_ = updater::CardFile(); // downloaded there
        } else if (update_selected_.empty()) {
            update_status_ = update_images_.empty() ? "Không có tệp .bin nào trên thẻ." : "Chạm một tệp .bin để chọn.";
            ShowUpdate();
            return;
        }
        panel_.ShowBusy(kTitle, "Đang ghi firmware… đừng tắt máy");
        int shown = -1;
        const std::string image = update_selected_;
        const bool ok = updater::InstallFile(image, [&](size_t done, size_t total) {
            NoteActivity();
            const int pct = total ? static_cast<int>(done * 100 / total) : 0;
            if (pct / 10 == shown / 10) return;
            shown = pct;
            char t[48];
            snprintf(t, sizeof(t), "Đang ghi… %d%%", pct);
            panel_.UpdateBusy(t);
        }, &error, image == updater::CardFile()); // the user's own files stay
        if (!ok) {
            update_status_ = error;
            ShowUpdate();
            return;
        }
        panel_.UpdateBusy("Đã cài xong. Máy khởi động lại…");
        stats_.Pause();
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
    }

    // ---- The file manager ----
    void ShowFiles() {
        mode_ = Mode::Files;
        files_visited_ = true;
        files_.SetProtected(book_.Path());
        files_.Open("/");
    }

    void OnFilesTouch(const metalio_touch_point_t& p, Gesture g) {
        const std::string name = files_.Path().substr(files_.Path().find_last_of('/') + 1);
        switch (files_.Touch(p.start_x, p.start_y, g)) {
        case FilesView::Event::kNone:
            break;
        case FilesView::Event::kExit:
            ShowExplore();
            break;
        case FilesView::Event::kOpenBook:
            if (!OpenBook(files_.Path())) files_.Show();
            break;
        case FilesView::Event::kInstall:
            update_selected_ = files_.Path();
            update_status_.clear();
            ShowUpdate();
            break;
        case FilesView::Event::kRename:
            StartTyping(Typing::FileRename, "Đổi tên", "Tên mới", files_.Path().substr(files_.Path().find_last_of('/') + 1),
                        "Lưu ›", true);
            break;
        case FilesView::Event::kNewFolder:
            StartTyping(Typing::NewFolder, "Thư mục mới", "Tên thư mục", "", "Tạo ›", true);
            break;
        }
        (void)name;
    }

    // ---- The quick panel ----
    bool QuickAllowed() const {
        return mode_ != Mode::NoteEdit && mode_ != Mode::Usb && mode_ != Mode::Quick &&
               !(mode_ == Mode::Apps && apps_app_.Running()) && // an app has the whole screen (and turns it)
               !(mode_ == Mode::Desk && desk_.Rotation() != 0) && // the panel reads touches the right way up only
               !(mode_ == Mode::Reader && (reader_.Selecting() || reader_.NoteOpen()));
    }

    QuickPanel::State QuickState() const {
        QuickPanel::State s;
        const Settings& cfg = Settings::Get();
        s.light_on = light_on_;
        s.level = cfg.LightLevel();
        s.warmth = cfg.LightWarmth();
        Wifi& w = Wifi::Get();
        s.wifi_on = w.Connected();
        s.wifi_note = w.Connected() ? w.SavedSsid() + " · " + w.Ip() : "";
        return s;
    }

    void OpenQuick() {
        if (mode_ == Mode::Reader && reader_.MenuOpen()) reader_.CloseMenu();
        quick_under_ = mode_ == Mode::LibHold ? Mode::Library : mode_;
        mode_ = Mode::Quick;
        quick_.Show(QuickState());
    }

    void CloseQuick() {
        mode_ = quick_under_;
        RedrawCurrent();
    }

    void OnQuickTouch(const metalio_touch_point_t& p, Gesture g) {
        Settings& cfg = Settings::Get();
        Frontlight& fl = Frontlight::GetInstance();
        switch (quick_.Touch(p.start_x, p.start_y, g)) {
        case QuickPanel::Event::kNone:
            return;
        case QuickPanel::Event::kClose:
            CloseQuick();
            return;
        case QuickPanel::Event::kLight:
            ToggleLight();
            break;
        case QuickPanel::Event::kLevel:
            if (quick_.Value() <= 0) {
                light_on_ = false;
                ApplyLight();
            } else {
                cfg.SetLightLevel(quick_.Value());
                if (!light_on_) {
                    light_on_ = true;
                    ApplyLight();
                } else {
                    fl.SetBrightness(static_cast<uint8_t>(quick_.Value()));
                }
            }
            break;
        case QuickPanel::Event::kWarmth:
            cfg.SetLightWarmth(quick_.Value());
            fl.SetWarmth(static_cast<uint8_t>(quick_.Value()));
            break;
        case QuickPanel::Event::kWifi: {
            if (quick_under_ == Mode::Transfer) {
                // Over the transfer page: the radio is the server's. Switching it (off, or
                // from the device's own Wi-Fi to a network) would leave the page with an
                // address nothing answers at, and the server kept running: the transfer ends.
                mode_ = quick_under_;
                StopTransfer();
                return;
            }
            WaitDeskFetch();
            Wifi& w = Wifi::Get();
            if (w.Connected()) {
                w.Stop();
            } else {
                // Joined: back to the screen under the panel (also after picking a network).
                const Mode under = quick_under_;
                auto back = [this, under] {
                    mode_ = under;
                    RedrawCurrent();
                };
                mode_ = under;
                if (!EnsureOnline("Wi-Fi", back, back)) return;
                back(); // joined: the screen under it again (the joining screen covered it)
                return;
            }
            UpdateStatusLine();
            quick_.Show(QuickState());
            return;
        }
        case QuickPanel::Event::kUsb:
            mode_ = quick_under_;
            StartUsb();
            return;
        case QuickPanel::Event::kSleep:
            mode_ = quick_under_;
            Standby();
            return;
        }
        quick_.Update(QuickState());
    }


    Mode mode_ = Mode::Library;
    Mode quick_under_ = Mode::Library; // the screen under the quick panel
    ui::Tab tab_ = ui::Tab::kLibrary;  // the last tab shown
    ExploreView explore_;
    RecorderView recorder_; // Thêm › Ghi âm (owns the loop while open)
    AiAnswerView ai_answer_; // "Giải thích / Dịch / Tóm tắt" (owns the loop while open)
    AiSettingsView ai_settings_; // Cài đặt › Trợ lý AI and its page for pasting keys
    AssistantView assistant_;    // Thêm › Trợ lý AI (owns the loop while open)
    AiVendor ai_typing_vendor_ = AiVendor::kGemini;
    std::string ai_paste_url_, ai_pending_book_;
    size_t ai_paste_shown_ = 0;
    ui::Sheet ai_sheet_;
    bool ai_sheet_open_ = false, ai_on_selection_ = false;
    static constexpr int64_t kAiWifiLingerUs = 120LL * 1000 * 1000;
    int64_t ai_wifi_off_at_ = 0; // Wi-Fi left on after Trợ lý AI goes off then (0: nothing pending)
    std::vector<AiAsk> ai_rows_;
    std::string ai_selection_; // the text last asked about (also the assistant's "selection" tool)
    size_t ai_selection_at_ = 0, ai_selection_end_ = 0;
    HomeView home_;
    QuickPanel quick_;
    DeskView desk_;
    bool pending_firmware_ = false;   // this boot runs a new firmware on trial
    std::string rolled_back_from_;    // a new firmware that was rolled back (said once)
    std::string update_status_;       // the update screen's message
    std::vector<std::string> update_images_; // the .bin files listed there
    std::string update_selected_;     // the one to install
    FilesView files_;
    int64_t desk_minute_ = -1;      // the minute Desk shows
    int pomodoro_day_ = -1;         // the local date of the Pomodoro's "today" totals
    int64_t desk_turn_check_ = 0;   // esp_timer time of the last orientation check
    int desk_turn_seen_ = 0;        // the orientation that check saw
    int64_t desk_pc_at_ = 0;        // esp_timer time of the last PC poll
    int64_t desk_failed_at_ = 0;    // of the last failed fetch (tried again after 5 minutes)
    std::string desk_note_;         // a line on Desk (an error)
    bool sd_ok_ = false;
    bool files_visited_ = false; // the file manager was opened: the library is read again before it is shown
    TxtBook book_;
    Highlights highlights_;
    LibraryView library_;
    ReaderView reader_;
    TocView toc_;
    HighlightsView highlights_view_;
    NoteEditor note_editor_;
    size_t note_begin_ = 0; // highlight whose note is being edited
    SettingsView settings_;
    ClockView clock_;
    ReadingStats stats_;

    // The Pokémon feature (pokemon_app.h) and what it asks of the app.
    struct PokemonHost : PokemonApp::Host {
        explicit PokemonHost(App& a) : app(a) {}
        void PokemonExit() override {
            if (app.pokemon_from_today_) app.ShowToday();
            else app.ShowExplore();
        }
        void PokemonWait(int ms) override { vTaskDelay(pdMS_TO_TICKS(ms)); }
        void PokemonType(const std::string& title, const std::string& hint, const std::string& initial,
                         std::function<void(bool, const std::string&)> done) override {
            app.pk_typing_done_ = std::move(done);
            app.StartTyping(Typing::PokemonText, title.c_str(), hint, initial, "Lưu ›", true);
        }
        App& app;
    };
    PokemonHost pokemon_host_{*this};
    PokemonApp pokemon_app_{pokemon_host_};

    // Thêm › Game Boy (gb_app.h) and what it asks of the app.
    struct GbHost : GbApp::Host {
        explicit GbHost(App& a) : app(a) {}
        void Standby() override { app.Standby(); }
        void PowerClick() override { app.OnPowerClick(); }
        void BeforePowerOff() override {
            app.BeforePowerOff();
            app.ShowPoweredOff(); // the off screen, not the game, once the power is gone
        }
        void WifiOff() override {
            app.server_.Stop();
            app.StopWifi();
            app.UpdateStatusLine();
        }
        App& app;
    };
    GbHost gb_host_{*this};
    GbApp gb_app_{gb_host_};

    // Thêm › Ứng dụng (apps_app.h) and what it asks of the app: Lua on its own
    // stack in PSRAM (lua_task.h), the radio for two-device play.
    struct AppsHost : AppsApp::Host {
        explicit AppsHost(App& a) : app(a) {}
        void AppsExit() override { app.ShowExplore(); }
        uint32_t AppsMillis() override { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
        peer_link::Transport* AppsRadio() override { return link_radio::DeviceTransport(); }
        void AppsRun(const std::function<void()>& fn) override { lua_task::Run(fn); }
        void AppsOnMain(const std::function<void()>& fn) override { lua_task::OnMain(fn); }
        void AppsYield() override { lua_task::Yield(); }
        int AppsBattery() override { return std::max(0, metalio_battery().level); }
        // The store: Wi-Fi as the other network features get it (a saved network, else the list).
        bool AppsOnline(std::function<void()> retry, std::function<void()> cancel) override {
            App& a = app;
            return a.EnsureOnline(
                "Cửa hàng ứng dụng",
                [&a, retry] {
                    a.mode_ = Mode::Apps;
                    retry();
                },
                [&a, cancel] {
                    a.mode_ = Mode::Apps;
                    cancel();
                });
        }
        bool AppsFetch(const std::string& url, std::string* body, std::string* error) override {
            HttpResponse r = HttpRequest("GET", url, {}, {}, 2 * 1024 * 1024);
            if (!r.Ok()) {
                *error = r.status ? "máy chủ trả lời " + std::to_string(r.status) : r.error;
                return false;
            }
            *body = std::move(r.body);
            return true;
        }
        void AppsOffline() override { app.StopWifi(); }
        App& app;
    };
    AppsHost apps_host_{*this};
    AppsApp apps_app_{apps_host_};
    PokemonReading pokemon_reading_;
    std::function<void(bool, const std::string&)> pk_typing_done_;
    bool pokemon_from_today_ = false; // opened from the Today card: back there on leaving
    Dictionary dict_;
    WifiView wifi_view_;
    BookServer server_;
    std::vector<Wifi::Network> networks_;
    std::string wifi_password_for_; // the network whose password is being typed
    bool wifi_sheet_open_ = false;   // the sheet of a saved network over the list
    // A task waiting for a network (EnsureOnline): run once joined, or the way back when the list is left.
    std::function<void()> net_after_, net_cancel_;
    std::string net_purpose_;
    std::string password_title_, transfer_url_;
    size_t shown_received_ = 0;
    Dictionary::Result looked_up_;
    size_t looked_up_at_ = 0;
    StatsView stats_view_;
    bool was_reading_ = false;
    int seen_turns_ = 0;
    int64_t tracked_activity_ = 0;
    int last_schedule_minute_ = -1;
    UsbView usb_;
    TextPage ui_{UiFont()};
    bool light_on_ = false;
    Bookmarks bookmarks_;
    bool toc_bookmarks_ = false; // the list view shows the bookmarks
    enum class TocList { Contents, Bookmarks, Search };
    TocList toc_list_ = TocList::Contents;
    bool searching_ = false; // the keyboard is the search box
    std::string search_query_, search_title_;
    std::vector<TocEntry> search_rows_;
    // The keyboard for a network setting or search (FinishTyping).
    Typing typing_ = Typing::None;
    std::string typing_title_;
    PanelView panel_;
    // KOSync.
    std::string ko_status_;
    NetFrom net_from_ = NetFrom::Settings; // where KOSync/OPDS go back to
    std::string ko_doc_path_, ko_doc_id_; // the document id of the open book, computed once
    size_t sync_remote_ = 0;              // the server's place in the book (SyncChoice)
    bool sync_exact_ = true;              // false: sync_remote_ is from a percentage, any byte (go to its paragraph)
    // OPDS.
    TocView opds_list_;
    std::vector<OpdsCatalog> catalogs_;
    int catalog_ = -1;          // the catalogue being browsed; -1: the list of catalogues
    std::vector<OpdsFeed> feeds_; // opened feeds, the one on screen last
    std::vector<TocEntry> opds_rows_;
    std::string opds_title_, opds_link_, opds_status_;
    size_t opds_book_ = 0; // entry of feeds_.back() on the book screen
    // Edge drag of the current touch (OnTouchMove): 0 none, 1 brightness, 2 warmth.
    int edge_ = 0;
    bool edge_checked_ = false, edge_active_ = false;
    int edge_from_ = 0, edge_value_ = 0;
    int64_t last_activity_ = esp_timer_get_time();
};

} // namespace

extern "C" void app_main(void) {
    logbook::Start(); // the recent log kept for "Lưu nhật ký"
    ESP_LOGI(TAG, "inkdesk starting");
    setenv("TZ", "ICT-7", 1); // Vietnam (GMT+7, no daylight saving); the RTC holds UTC
    tzset();
    InitNvs();
    if (metalio_bsp_init() != ESP_OK) {
        ESP_LOGE(TAG, "BSP init failed; staying idle so the log can be read");
        return;
    }
    MetalioAccel_SetAppTracking(true);
    metalio_touch_set_contacts_cb(OnTouchContacts);

    // Large (8.4 KB): off the main task stack, and in PSRAM rather than
    // internal RAM (EXT_RAM_BSS_ATTR; zeroed at start-up, built here).
    EXT_RAM_BSS_ATTR static App app;
    app.Start();

    bool was_down[4] = {};
    bool held_keys[4] = {}, key_long_fired[4] = {}; // volume keys acting on release (App::WantsKeyHold)
    int64_t key_down_at[4] = {};
    constexpr int64_t kKeyLongUs = 500 * 1000; // dpReader: long press 500 ms
    int64_t last_status = 0;
    while (true) {
        metalio_touch_point_t p;
        if (app.ActsOnPress()) {
            // Keyboard: every press since the last pass (also those made during
            // the last refresh), then one screen update for all of them.
            metalio_touch_read(&p); // keeps the driver's own latch from replaying these later
            int x = 0, y = 0, n = 0;
            while (app.ActsOnPress() && g_presses.Pop(&x, &y)) {
                app.OnPress(x, y);
                ++n;
            }
            if (n > 0) {
                app.NoteActivity();
                app.FlushPresses();
            }
            if (!app.ActsOnPress()) { // closed: this touch must not reach the page
                while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10));
                metalio_touch_read(&p); // a replayed release
                g_presses.Clear();
                ESP_LOGI(TAG, "keyboard closed: %d presses seen by the touch feed (%d only at their lift)",
                         g_press_count.exchange(0), g_lift_taps.exchange(0));
            }
        } else if (metalio_touch_read(&p)) {
            app.NoteActivity();
            if (p.raw_y >= 1250) ESP_LOGI(TAG, "touch below the screen: raw %d,%d", p.raw_x, p.raw_y);
            if (const int key = TouchKeyAt(p.raw_x, p.raw_y); key >= 0) {
                // A touch key under the screen (the panel reports it past the
                // bottom edge): held 0.5 s is a long press, it buzzes then.
                const int64_t down_at = esp_timer_get_time();
                bool buzzed = false;
                app.KeyTick();
                while (metalio_touch_read(&p)) {
                    if (!buzzed && esp_timer_get_time() - down_at >= kTouchKeyLongUs) {
                        MetalioVibe_Pulse();
                        buzzed = true;
                    }
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                app.OnTouchKey(key, buzzed);
            } else {
                app.TouchTick();
                // Act on release; a long hold buzzes once when it starts to count.
                const int64_t down_at = esp_timer_get_time();
                bool buzzed = false;
                while (metalio_touch_read(&p)) {
                    app.OnTouchMove(p);
                    if (!buzzed && app.WantsLongPress() && esp_timer_get_time() - down_at >= kLongPressUs) {
                        MetalioVibe_Pulse();
                        buzzed = true;
                    }
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                app.OnTouchRelease(p, esp_timer_get_time() - down_at);
            }
        }

        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) { // the power key is handled through its click latch below
            const bool down = MetalioKeys_IsDown(k);
            const int64_t now = esp_timer_get_time();
            if (down && !was_down[k]) {
                app.NoteActivity();
                app.KeyTick();
                // In a book the volume keys act on release (a hold steps a
                // chapter, dpReader-style); elsewhere at once.
                held_keys[k] = app.WantsKeyHold(); // all three in a book: short and long
                key_down_at[k] = now;
                key_long_fired[k] = false;
                if (!held_keys[k]) app.OnKey(k);
            } else if (down && held_keys[k] && !key_long_fired[k] && now - key_down_at[k] >= kKeyLongUs) {
                key_long_fired[k] = true;
                app.NoteActivity();
                app.OnKeyLong(k);
            } else if (!down && was_down[k] && held_keys[k]) {
                held_keys[k] = false;
                if (!key_long_fired[k]) app.OnKey(k);
            }
            was_down[k] = down;
        }
        if (MetalioKeys_TakePowerClick()) {
            app.NoteActivity();
            app.KeyTick();
            app.OnPowerClick();
        }
        if (MetalioKeys_TakeShutdownPulse()) app.PowerOff(); // the off screen first, then the pulse

        app.Poll();
        app.MaybeStandby();
        const int64_t now = esp_timer_get_time();
        if (now - last_status > 10 * 1000 * 1000) {
            last_status = now;
            LogStatus();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
