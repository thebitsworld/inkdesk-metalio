#include "gb_game.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include "gb_layout.h"
#include "gb_library.h"
#include "metalio_bsp.h"
#include "metalio_rtc.h"
#include "safe_file.h"
#include "settings.h"
#include "ui.h"

#define TAG "GameBoy"

using namespace ui;

namespace {

constexpr size_t kFrameBytes = GB_EMU_W * GB_EMU_H;

// Fingers on the touch buttons, kept by the touch task (GbTouchContacts).
std::atomic<bool> g_touch_on{false};
std::atomic<uint8_t> g_touch_buttons{0};

// Luma -> the 4 rows (logical x offset in the block) of 2 framebuffer bytes
// (4 pixels along logical y, two a byte, the even one low): gb_layout.h's grays.
// [0]: four levels; [1]: black and white dots (GbGame::kStyleDots).
// 4 KB, in PSRAM (cached; read per picture by the game's drawing task).
EXT_RAM_BSS_ATTR uint8_t g_block[2][256][4][2];
bool g_block_ready = false;

void BuildBlocks() {
    if (g_block_ready) return;
    for (int s = 0; s < 2; ++s) {
        const int levels = s == 0 ? gb::kGrayLevels : 2;
        for (int l = 0; l < 256; ++l) {
            for (int i = 0; i < 4; ++i) {
                const uint8_t luma = static_cast<uint8_t>(l);
                g_block[s][l][i][0] = static_cast<uint8_t>(gb::GrayOf(luma, i, 0, levels) |
                                                           (gb::GrayOf(luma, i, 1, levels) << 4));
                g_block[s][l][i][1] = static_cast<uint8_t>(gb::GrayOf(luma, i, 2, levels) |
                                                           (gb::GrayOf(luma, i, 3, levels) << 4));
            }
        }
    }
    g_block_ready = true;
}

uint8_t* PsramAlloc(size_t n) {
    return static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

// The two grays' brightness (Settings "Mức xám game"), as pushes from black
// out of the 12 of a full swing, scaled to the configured swing. The panel's
// own DU table puts them at 2 and 4 ("Đậm"), which looked nearly black.
// With the swing (Settings "Độ rõ hình game": 12, 15 or 18 pushes for a full
// black/white move; the panel's own DU needs 18, and 12 let the old picture
// show through within a few updates on the owner's unit).
void ApplyGameGrays() {
    constexpr int kDark[] = {2, 3, 4, 5};
    constexpr int kLight[] = {4, 6, 8, 9};
    constexpr int kSwing[] = {12, 15, 18};
    const int i = std::clamp(Settings::Get().Index(Setting::kGameGrays), 0, 3);
    const int swing = kSwing[std::clamp(Settings::Get().Index(Setting::kGameSwing), 0, 2)];
    int light = std::min(swing - 1, (kLight[i] * swing + 6) / 12);
    int dark = std::max(1, std::min(light - 1, (kDark[i] * swing + 6) / 12));
    if (light <= dark) light = dark + 1;
    const esp_err_t err = metalio_panel_set_game_ladder(swing, dark, light);
    if (err != ESP_OK) ESP_LOGW(TAG, "game ladder %d %d/%d: %s", swing, dark, light, esp_err_to_name(err));
}

// When the game area gets its clean (Settings "Làm sạch hình game"). Only
// after pictures changed: a still screen gathers no ghosts.
bool CleanDue(int64_t now, int64_t last_clean, int64_t last_change, int pictures) {
    constexpr int64_t kSecond = 1000 * 1000;
    if (pictures <= 0) return false;
    switch (Settings::Get().Index(Setting::kGameClean)) {
    case 0: // when the picture stands still (a dialogue, a menu) after enough play, and at least once a minute
        if (pictures >= 15 && now - last_change >= 3 * kSecond / 2 && now - last_clean >= 8 * kSecond) return true;
        return now - last_clean >= 60 * kSecond;
    case 1: return now - last_clean >= 20 * kSecond;
    case 2: return now - last_clean >= 45 * kSecond;
    default: return false; // only from the menu
    }
}

void FreeAndNull(uint8_t*& p) {
    if (p) heap_caps_free(p);
    p = nullptr;
}

std::string Mb(size_t bytes) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%.1f", bytes / (1024.0 * 1024.0));
    std::string s = buf;
    std::replace(s.begin(), s.end(), '.', ',');
    return s + " MB";
}

// A quick-save / resume file: this header, the core's context, the cartridge RAM.
struct StateHeader {
    char magic[4]; // "IKGB"
    uint16_t version;
    uint8_t color;
    uint8_t reserved;
    uint32_t core_size;
    uint32_t ram_size;
    uint32_t rom_size;
    uint8_t rom_check[3]; // header checksum 0x14D, global checksum 0x14E-0x14F
    uint8_t reserved2;
    char title[16];
};
constexpr uint16_t kStateVersion = 1;

void TriangleIcon(const Rect& box, std::initializer_list<float> pts) {
    Shape s(box.x, box.y, box.w);
    s.FillPoly(pts);
    s.Draw(kWhite, kBlack);
}

void DrawControls() {
    using namespace gb;
    const int a = kPadArm;
    RoundFill({kPadCx - a * 3 / 2, kPadCy - a / 2, a * 3, a}, 16, kBlack);
    RoundFill({kPadCx - a / 2, kPadCy - a * 3 / 2, a, a * 3}, 16, kBlack);
    TriangleIcon({kPadCx - a / 2, kPadCy - a * 3 / 2, a, a}, {12, 6, 18, 15, 6, 15});
    TriangleIcon({kPadCx - a / 2, kPadCy + a / 2, a, a}, {6, 9, 18, 9, 12, 18});
    TriangleIcon({kPadCx - a * 3 / 2, kPadCy - a / 2, a, a}, {6, 12, 15, 6, 15, 18});
    TriangleIcon({kPadCx + a / 2, kPadCy - a / 2, a, a}, {18, 12, 9, 6, 9, 18});
    Disc(kACx, kACy, kRoundR, kBlack);
    TextMiddle(UiSize::kHuge, "A", {kACx - kRoundR, kACy - kRoundR, 2 * kRoundR, 2 * kRoundR}, true, kWhite, kBlack);
    Disc(kBCx, kBCy, kRoundR, kBlack);
    TextMiddle(UiSize::kHuge, "B", {kBCx - kRoundR, kBCy - kRoundR, 2 * kRoundR, 2 * kRoundR}, true, kWhite, kBlack);
    for (const auto& [box, label] : {std::pair{kSelectButton, "SELECT"}, std::pair{kStartButton, "START"}}) {
        const Rect r{box.x, box.y, box.w, box.h};
        RoundFill(r, box.h / 2, kInk2);
        TextMiddle(UiSize::kSmallBold, label, r, true, kWhite, kInk2);
    }
    TextCenter(UiSize::kCaption, "BOOT hoặc Menu: tạm dừng · Âm lượng +/−: A/B · giữ phím trái dưới màn: thoát",
               kW / 2, kH - 18, kInk2, kWhite, kW - 2 * kPad);
}

} // namespace

void GbTouchContacts(int n, const int* ids, const int* lx, const int* ly, const bool* lifted) {
    (void)ids;
    if (!g_touch_on.load(std::memory_order_relaxed)) return;
    uint8_t b = 0;
    for (int i = 0; i < n; ++i) {
        if (!lifted[i]) b |= gb::ButtonsAt(lx[i], ly[i]);
    }
    g_touch_buttons.store(b, std::memory_order_relaxed);
}

// ---- Open / close ------------------------------------------------------------

std::string GbGame::Open(const std::string& rom_path) {
    Close();
    BuildBlocks();
    rom_path_ = rom_path;
    base_ = GbBasePath(rom_path);
    const size_t slash = base_.find_last_of('/');
    title_ = slash == std::string::npos ? base_ : base_.substr(slash + 1);

    FILE* f = fopen(rom_path.c_str(), "rb");
    if (!f) return "Không mở được tệp trò chơi.";
    fseek(f, 0, SEEK_END);
    const long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t header[0x150];
    if (file_size < 0x8000 || fread(header, 1, sizeof(header), f) != sizeof(header)) {
        fclose(f);
        return "Tệp này không phải ROM Game Boy (quá nhỏ).";
    }
    const size_t expected = gb_emu_rom_size_from_header(header, sizeof(header));
    if (expected == 0 || expected > kMaxRomBytes) {
        fclose(f);
        char buf[96];
        snprintf(buf, sizeof(buf), "ROM khai báo kích thước lạ (mã %02X): không hỗ trợ.", header[0x148]);
        return buf;
    }
    // The image the header declares (a dump with padding after it is cut; a
    // short one is filled with 0xFF, as an empty ROM reads).
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    constexpr size_t kMargin = 512 * 1024; // saves, frames, the rest of the firmware
    if (expected + kMargin > largest) {
        fclose(f);
        return "Trò chơi quá lớn: cần " + Mb(expected) + " bộ nhớ, máy chỉ còn " +
               Mb(largest > kMargin ? largest - kMargin : 0) + " trống.";
    }
    rom_ = PsramAlloc(expected);
    if (!rom_) {
        fclose(f);
        return "Không đủ bộ nhớ để nạp trò chơi.";
    }
    memset(rom_, 0xFF, expected);
    memcpy(rom_, header, sizeof(header));
    size_t got = sizeof(header);
    const size_t want = std::min(expected, static_cast<size_t>(file_size));
    while (got < want) {
        const size_t n = fread(rom_ + got, 1, std::min<size_t>(64 * 1024, want - got), f);
        if (n == 0) break;
        got += n;
    }
    fclose(f);
    if (got < want) {
        Close();
        return "Đọc tệp trò chơi bị lỗi (thẻ nhớ?).";
    }
    rom_size_ = expected;

    int err = 0;
    emu_ = gb_emu_create(rom_, rom_size_, &GbGame::OnLine, &GbGame::OnError, this, &err);
    if (!emu_) {
        char buf[120];
        switch (err) {
        case GB_EMU_ERR_CARTRIDGE:
            snprintf(buf, sizeof(buf), "Loại băng game (mã %02X) chưa được hỗ trợ.", header[0x147]);
            break;
        case GB_EMU_ERR_CHECKSUM:
            snprintf(buf, sizeof(buf), "ROM hỏng: sai tổng kiểm tra ở phần đầu.");
            break;
        case GB_EMU_ERR_HEADER:
            snprintf(buf, sizeof(buf), "Phần đầu ROM không hợp lệ.");
            break;
        default:
            snprintf(buf, sizeof(buf), "Không đủ bộ nhớ cho trình giả lập.");
            break;
        }
        Close();
        return buf;
    }
    size_t save = 0;
    if (gb_emu_save_size(emu_, &save) < 0) {
        Close();
        return "Không rõ dung lượng RAM của băng game.";
    }
    if (save > 0) {
        ram_ = PsramAlloc(save);
        ram_copy_ = PsramAlloc(save);
        if (!ram_ || !ram_copy_) {
            Close();
            return "Không đủ bộ nhớ cho bản lưu.";
        }
        memset(ram_, 0, save);
        ram_size_ = save;
        // A .sav from another emulator may carry the clock after the RAM: only the RAM is taken.
        if (FILE* s = OpenSafely(base_ + ".sav")) {
            const size_t n = fread(ram_, 1, save, s);
            fclose(s);
            ESP_LOGI(TAG, "battery save: %u of %u bytes", static_cast<unsigned>(n), static_cast<unsigned>(save));
        }
        memcpy(ram_copy_, ram_, save);
        gb_emu_set_cart_ram(emu_, ram_, save);
        gb_emu_set_ram_written(emu_, &GbGame::OnRamWritten);
    }
    for (auto& b : buf_) {
        b = PsramAlloc(kFrameBytes);
        if (!b) {
            Close();
            return "Không đủ bộ nhớ cho hình.";
        }
        memset(b, 255, kFrameBytes);
    }
    shown_ = PsramAlloc(kFrameBytes);
    if (!shown_) {
        Close();
        return "Không đủ bộ nhớ cho hình.";
    }
    memset(shown_, 255, kFrameBytes);
    SyncRtc();
    // Standby left the whole game here (it may have powered off since): back where it was.
    struct stat st = {};
    if (stat(ResumePath().c_str(), &st) == 0) {
        if (LoadState(ResumePath())) ESP_LOGI(TAG, "resumed from %s", ResumePath().c_str());
        remove(ResumePath().c_str());
    }
    quit_ = false;
    run_ = false;
    emu_done_ = draw_done_ = false;
    failed_ = false;
    xTaskCreatePinnedToCore(&GbGame::EmuEntry, "gb_emu", 6144, this, 3, &emu_task_, kEmuCore);
    xTaskCreatePinnedToCore(&GbGame::DrawEntry, "gb_draw", 6144, this, 3, &draw_task_, 1 - kEmuCore);
    ESP_LOGI(TAG, "opened %s: ROM %u KB, RAM %u B, %s core; PSRAM free %u KB, internal %u KB", title_.c_str(),
             static_cast<unsigned>(rom_size_ / 1024), static_cast<unsigned>(ram_size_), Color() ? "CGB" : "DMG",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    return {};
}

void GbGame::StopTasks() {
    run_ = false;
    quit_ = true;
    for (int i = 0; i < 300 && ((emu_task_ && !emu_done_) || (draw_task_ && !draw_done_)); ++i) {
        if (draw_task_) xTaskNotifyGive(draw_task_);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    emu_task_ = draw_task_ = nullptr;
}

void GbGame::Close() {
    if (emu_task_ || draw_task_) Pause();
    StopTasks();
    if (emu_ && !SaveBattery()) ESP_LOGE(TAG, "battery save NOT written: %s.sav", base_.c_str());
    if (emu_) gb_emu_destroy(emu_);
    emu_ = nullptr;
    FreeAndNull(rom_);
    FreeAndNull(ram_);
    FreeAndNull(ram_copy_);
    for (auto& b : buf_) FreeAndNull(b);
    FreeAndNull(shown_);
    rom_size_ = ram_size_ = 0;
    dirty_ = false;
    g_touch_on = false;
    g_touch_buttons = 0;
}

bool GbGame::Color() const { return emu_ && gb_emu_is_color(emu_); }

bool GbGame::Failed(std::string* why) const {
    if (!failed_) return false;
    if (why) {
        char buf[160];
        snprintf(buf, sizeof(buf), "Trò chơi gặp lỗi giả lập (mã %d tại %04X) và đã dừng. Bản lưu pin vẫn được giữ.",
                 error_code_, error_addr_);
        *why = buf;
    }
    return true;
}

void GbGame::SyncRtc() {
    if (!emu_ || !MetalioRtc_TimeValid()) return;
    const time_t now = time(nullptr);
    struct tm local = {};
    localtime_r(&now, &local);
    gb_emu_set_rtc(emu_, &local);
}

// ---- Run / pause -------------------------------------------------------------

bool GbGame::WaitIdle() {
    for (int i = 0; i < 300; ++i) { // a CLEAN in progress takes ~0.6 s
        if ((!emu_task_ || emu_idle_) && (!draw_task_ || draw_idle_)) return true;
        if (draw_task_) xTaskNotifyGive(draw_task_);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGW(TAG, "tasks did not stop in 3 s");
    return false;
}

void GbGame::Resume() {
    if (!emu_) return;
    g_touch_buttons = 0;
    g_touch_on = true;
    metalio_panel_fast_begin();
    frames_ = 0;
    pictures_ = 0;
    pulse_used_ = false;
    resumed_at_ = esp_timer_get_time();
    run_ = true;
    if (draw_task_) xTaskNotifyGive(draw_task_);
}

void GbGame::Pause() {
    const bool was = run_.exchange(false);
    WaitIdle();
    g_touch_on = false;
    g_touch_buttons = 0;
    if (was) {
        metalio_panel_pulse_end(); // lets the last picture settle
        metalio_panel_fast_end();
        Stats st;
        st.seconds = static_cast<float>(esp_timer_get_time() - resumed_at_) / 1e6f;
        if (st.seconds > 0.5f) {
            st.emulated = static_cast<float>(frames_.load()) / st.seconds;
            st.pictures = static_cast<float>(pictures_.load()) / st.seconds;
        }
        st.pulse = pulse_used_.load();
        if (st.pulse) {
            const metalio_pulse_stats_t ps = metalio_panel_pulse_stats();
            if (ps.busy_us > 0) st.scans = static_cast<float>(ps.scans) * 1e6f / static_cast<float>(ps.busy_us);
        }
        stats_ = st;
        ESP_LOGI(TAG, "paused after %.1f s: %u frames emulated (%.1f/s), %u pictures (%.1f/s)%s, scans %.1f/s",
                 static_cast<double>(st.seconds), static_cast<unsigned>(frames_.load()),
                 static_cast<double>(st.emulated), static_cast<unsigned>(pictures_.load()),
                 static_cast<double>(st.pictures), st.pulse ? " pulse" : "", static_cast<double>(st.scans));
    }
}

// ---- Emulator task -----------------------------------------------------------

void GbGame::EmuEntry(void* self) {
    static_cast<GbGame*>(self)->EmuLoop();
    static_cast<GbGame*>(self)->emu_done_ = true;
    vTaskDelete(nullptr);
}

void GbGame::OnLine(void* user, const uint8_t* luma, unsigned line) {
    auto* g = static_cast<GbGame*>(user);
    if (line < GB_EMU_H) memcpy(g->buf_[g->write_] + line * GB_EMU_W, luma, GB_EMU_W);
}

void GbGame::OnError(void* user, int error, uint16_t addr) {
    auto* g = static_cast<GbGame*>(user);
    if (g->failed_) return;
    g->error_code_ = error;
    g->error_addr_ = addr;
    g->failed_ = true;
    ESP_LOGE(TAG, "core error %d at %04X", error, addr);
}

void GbGame::OnRamWritten(void* user) { static_cast<GbGame*>(user)->dirty_.store(true, std::memory_order_relaxed); }

void GbGame::EmuLoop() {
    const int64_t tick_us = static_cast<int64_t>(portTICK_PERIOD_MS) * 1000;
    int64_t next = esp_timer_get_time();
    int without_sleep = 0;
    int64_t report_at = next + 10 * 1000000LL;
    uint32_t report_frames = 0;
    while (!quit_) {
        // Idle first, then check: Pause() sees either this frame's start or the idle mark.
        emu_idle_ = false;
        if (!run_ || failed_) {
            emu_idle_ = true;
            vTaskDelay(pdMS_TO_TICKS(5));
            next = esp_timer_get_time();
            continue;
        }
        const uint8_t held = static_cast<uint8_t>(g_touch_buttons.load(std::memory_order_relaxed) |
                                                  key_buttons_.load(std::memory_order_relaxed) |
                                                  pad_buttons_.load(std::memory_order_relaxed));
        gb_emu_set_buttons(emu_, held);
        const bool draw = want_frame_.load();
        gb_emu_set_draw(emu_, draw);
        gb_emu_run_frame(emu_);
        if (draw) {
            {
                std::lock_guard<std::mutex> lock(frame_mu_);
                std::swap(write_, ready_);
                fresh_ = true;
            }
            want_frame_ = false;
            if (draw_task_) xTaskNotifyGive(draw_task_);
        }
        frames_.fetch_add(1, std::memory_order_relaxed);
        ++report_frames;
        next += GB_EMU_FRAME_US;
        int64_t now = esp_timer_get_time();
        const int64_t wait = next - now;
        if (wait >= tick_us) {
            vTaskDelay(static_cast<TickType_t>(wait / tick_us));
            without_sleep = 0;
        } else if (wait > 0) {
            while (esp_timer_get_time() < next) {
            }
        } else if (-wait > 100 * 1000) {
            next = now; // far behind (a slow scene): drop the lost time instead of racing
        }
        if (++without_sleep >= 8) { // never starve the core's idle task (watchdog)
            vTaskDelay(1);
            without_sleep = 0;
        }
        now = esp_timer_get_time();
        if (now >= report_at) {
            ESP_LOGI(TAG, "emulation %.1f frames/s (Game Boy: 59.7), %u pictures",
                     report_frames * 1e6 / (now - report_at + 10 * 1000000LL), static_cast<unsigned>(pictures_.load()));
            report_at = now + 10 * 1000000LL;
            report_frames = 0;
        }
    }
    emu_idle_ = true;
}

// ---- Drawer task -------------------------------------------------------------

void GbGame::DrawEntry(void* self) {
    static_cast<GbGame*>(self)->DrawLoop();
    static_cast<GbGame*>(self)->draw_done_ = true;
    vTaskDelete(nullptr);
}

void GbGame::Blit(const uint8_t* frame, int gx0, int gy0, int gx1, int gy1) {
    using namespace gb;
    uint8_t* fb = metalio_panel_framebuffer();
    if (!fb || metalio_panel_rotation() != 0) { // not the layout the fast path knows
        for (int gy = gy0; gy < gy1; ++gy) {
            for (int gx = gx0; gx < gx1; ++gx) {
                const uint8_t l = frame[gy * GB_EMU_W + gx];
                for (int i = 0; i < kScale; ++i) {
                    for (int j = 0; j < kScale; ++j) {
                        metalio_panel_pixel(kGameX + gx * kScale + i, kGameY + gy * kScale + j,
                                            GrayOf(l, i, j, style_ == kStyleDots ? 2 : kGrayLevels));
                    }
                }
            }
        }
        return;
    }
    // Native landscape, 4 bits a pixel: logical (x, y) is native column y, row W-1-x
    // (metalio_panel_get_pixel), so a Game Boy row is a run of bytes in 4 native rows.
    constexpr int kStride = METALIO_LOGICAL_H / 2;
    for (int gy = gy0; gy < gy1; ++gy) {
        const int col = (kGameY + gy * kScale) / 2;
        const uint8_t* src = frame + gy * GB_EMU_W;
        for (int gx = gx0; gx < gx1; ++gx) {
            const uint8_t(*blk)[2] = g_block[style_ == kStyleDots ? 1 : 0][src[gx]];
            const int x = kGameX + gx * kScale;
            for (int i = 0; i < kScale; ++i) {
                uint8_t* p = fb + (METALIO_LOGICAL_W - 1 - (x + i)) * kStride + col;
                p[0] = blk[i][0];
                p[1] = blk[i][1];
            }
        }
    }
}

void GbGame::DrawLoop() {
    using namespace gb;
    int64_t last_picture = 0;
    int64_t last_clean = esp_timer_get_time();
    bool was_running = false;
    bool pulse = false; // the pulse scan drives the picture (Settings: Màn hình game, Nhanh)
    int64_t last_change = 0;      // last picture that changed something
    int pictures_since_clean = 0; // changed pictures since the last clean
    int64_t last_fps = 0;         // the pictures-a-second line under the game
    while (!quit_) {
        draw_idle_ = false;
        if (!run_) {
            draw_idle_ = true;
            was_running = false;
            pulse = false; // Pause() ends the scan
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            continue;
        }
        int64_t now = esp_timer_get_time();
        if (!was_running) { // just resumed: the screen was drawn whole (DrawScreen), clean
            was_running = true;
            last_clean = now;
            last_change = now;
            pictures_since_clean = 0;
            last_fps = now;
            fps_frames_ = frames_.load();
            fps_pictures_ = pictures_.load();
            fps_scans_ = 0;
            fps_busy_us_ = 0;
            if (Settings::Get().Index(Setting::kGameScreen) == 1) {
                const esp_err_t err = metalio_panel_pulse_begin(kGameX, kGameY, kGameW, kGameH);
                pulse = err == ESP_OK;
                pulse_used_ = pulse;
                if (!pulse) ESP_LOGW(TAG, "fast screen unavailable (%s); game waveform", esp_err_to_name(err));
            }
        }
        if (pulse && !metalio_panel_pulse_active()) {
            pulse = false; // the scanner gave up (stalled scans): back to the waveform
            clean_due_ = true;
        }
        if (clean_due_.exchange(false) || CleanDue(now, last_clean, last_change, pictures_since_clean)) {
            metalio_panel_refresh_area(METALIO_REFRESH_CLEAN, kGameX, kGameY, kGameW, kGameH);
            last_clean = esp_timer_get_time();
            pictures_since_clean = 0;
            continue;
        }
        if (Settings::Get().Index(Setting::kGameFps) == 1 && now - last_fps >= kFpsEveryUs) {
            ShowFps(now - last_fps, pulse);
            last_fps = esp_timer_get_time();
        }
        const int64_t min_gap = pulse ? kMinPulseUs : kMinDisplayUs;
        if (now - last_picture < min_gap) {
            vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS((min_gap - (now - last_picture)) / 1000)));
            continue;
        }
        want_frame_ = true;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40)); // a frame lands within ~17 ms
        bool have = false;
        {
            std::lock_guard<std::mutex> lock(frame_mu_);
            if (fresh_) {
                std::swap(ready_, draw_);
                fresh_ = false;
                have = true;
            }
        }
        if (!have || !run_) continue;
        last_picture = esp_timer_get_time();
        int x0, y0, x1, y1;
        const uint8_t* frame = buf_[draw_];
        if (!ChangedBox(frame, shown_, &x0, &y0, &x1, &y1)) continue; // a still picture costs nothing
        Blit(frame, x0, y0, x1, y1);
        for (int y = y0; y < y1; ++y) memcpy(shown_ + y * GB_EMU_W + x0, frame + y * GB_EMU_W + x0, x1 - x0);
        const int px = kGameX + x0 * kScale, py = kGameY + y0 * kScale;
        const int pw = (x1 - x0) * kScale, ph = (y1 - y0) * kScale;
        if (!pulse || metalio_panel_pulse_frame(px, py, pw, ph) != ESP_OK) {
            metalio_panel_refresh_area(style_ == kStyleDots ? METALIO_REFRESH_FAST : METALIO_REFRESH_GAME, px, py,
                                       pw, ph);
        }
        pictures_.fetch_add(1, std::memory_order_relaxed);
        last_change = esp_timer_get_time();
        ++pictures_since_clean;
    }
    draw_idle_ = true;
}

// The pictures-a-second line under the controls (Settings "Hiện số hình/giây"):
// rates over the last `span_us`, drawn and refreshed by the drawer itself.
void GbGame::ShowFps(int64_t span_us, bool pulse) {
    const uint32_t f = frames_.load(), p = pictures_.load();
    const double secs = std::max<double>(0.001, static_cast<double>(span_us) / 1e6);
    const double emulated = static_cast<double>(f - fps_frames_) / secs;
    const double pictures = static_cast<double>(p - fps_pictures_) / secs;
    fps_frames_ = f;
    fps_pictures_ = p;
    char buf[96];
    if (pulse) {
        const metalio_pulse_stats_t ps = metalio_panel_pulse_stats();
        const int scans = ps.scans - fps_scans_;
        const int64_t busy = ps.busy_us - fps_busy_us_;
        fps_scans_ = ps.scans;
        fps_busy_us_ = ps.busy_us;
        snprintf(buf, sizeof(buf), "%.0f hình/giây · quét %.0f lần/giây · giả lập %.1f", pictures,
                 busy > 0 ? scans * 1e6 / static_cast<double>(busy) : 0.0, emulated);
    } else {
        snprintf(buf, sizeof(buf), "%.1f hình/giây · giả lập %.1f khung/giây", pictures, emulated);
    }
    const Rect r{0, kH - kFpsH, kW, kFpsH};
    Fill(r, kWhite);
    TextCenter(UiSize::kCaption, buf, kW / 2, r.y + 30, kInk2);
    metalio_panel_refresh_area(METALIO_REFRESH_FAST, r.x, r.y, r.w, r.h);
}

void GbGame::DrawScreen() {
    using namespace gb;
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    const Rect menu{kMenuButton.x, kMenuButton.y, kMenuButton.w, kMenuButton.h};
    Text(UiSize::kTitle, title_, kPad, menu.CenterY() + 12, kBlack, kWhite, menu.x - kPad - 16);
    RoundFrame(menu, 14, 3, kBlack);
    TextMiddle(UiSize::kBodyBold, "Menu", menu, true);
    Frame({kGameX - 3, kGameY - 3, kGameW + 6, kGameH + 6}, 2, kBlack);
    style_ = Settings::Get().Index(Setting::kGameStyle) == 1 ? kStyleDots : kStyleGrays;
    if (shown_) Blit(shown_, 0, 0, GB_EMU_W, GB_EMU_H);
    DrawControls();
    ApplyGameGrays(); // before the full refresh that lays the picture down
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- Saves -------------------------------------------------------------------

bool GbGame::SaveBattery() {
    if (!emu_ || ram_size_ == 0 || !dirty_) return true;
    const bool was = run_.exchange(false);
    WaitIdle();
    memcpy(ram_copy_, ram_, ram_size_);
    dirty_ = false;
    if (was) run_ = true;
    const std::string path = base_ + ".sav";
    FILE* f = CreateSafely(path);
    const bool ok = f && CommitFile(f, path, fwrite(ram_copy_, 1, ram_size_, f) == ram_size_);
    if (!ok) dirty_ = true; // tried again at the next save
    ESP_LOGI(TAG, "battery save %s: %s", ok ? "written" : "NOT written", path.c_str());
    return ok;
}

bool GbGame::SaveState(const std::string& path) {
    if (!emu_) return false;
    StateHeader h = {};
    memcpy(h.magic, "IKGB", 4);
    h.version = kStateVersion;
    h.color = Color() ? 1 : 0;
    h.core_size = static_cast<uint32_t>(gb_emu_state_size(emu_));
    h.ram_size = static_cast<uint32_t>(ram_size_);
    h.rom_size = static_cast<uint32_t>(rom_size_);
    memcpy(h.rom_check, rom_ + 0x14D, 3);
    memcpy(h.title, rom_ + 0x134, sizeof(h.title));
    uint8_t* core = PsramAlloc(h.core_size + ram_size_);
    if (!core) return false;
    const bool was = run_.exchange(false);
    WaitIdle();
    gb_emu_save_state(emu_, core);
    if (ram_size_) memcpy(core + h.core_size, ram_, ram_size_);
    if (was) run_ = true;
    FILE* f = CreateSafely(path);
    bool ok = f != nullptr;
    if (f) {
        ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(core, 1, h.core_size + ram_size_, f) == h.core_size + ram_size_;
        ok = CommitFile(f, path, ok);
    }
    heap_caps_free(core);
    ESP_LOGI(TAG, "state %s: %s", ok ? "saved" : "NOT saved", path.c_str());
    return ok;
}

bool GbGame::LoadState(const std::string& path) {
    if (!emu_) return false;
    FILE* f = OpenSafely(path);
    if (!f) return false;
    StateHeader h = {};
    const uint32_t core_size = static_cast<uint32_t>(gb_emu_state_size(emu_));
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && memcmp(h.magic, "IKGB", 4) == 0 && h.version == kStateVersion &&
              h.color == (Color() ? 1 : 0) && h.core_size == core_size && h.ram_size == ram_size_ &&
              h.rom_size == rom_size_ && memcmp(h.rom_check, rom_ + 0x14D, 3) == 0;
    // Everything read aside first: a short or foreign file leaves the game as it is.
    uint8_t* data = ok ? PsramAlloc(core_size + ram_size_) : nullptr;
    ok = ok && data && fread(data, 1, core_size + ram_size_, f) == core_size + ram_size_;
    fclose(f);
    if (ok) {
        const bool was = run_.exchange(false);
        WaitIdle();
        gb_emu_load_state(emu_, data);
        if (ram_size_) memcpy(ram_, data + core_size, ram_size_);
        dirty_ = ram_size_ > 0; // the RAM it brought back goes to the .sav at the next save
        SyncRtc();
        if (was) run_ = true;
    }
    if (data) heap_caps_free(data);
    ESP_LOGI(TAG, "state %s: %s", ok ? "loaded" : "NOT loaded", path.c_str());
    return ok;
}
