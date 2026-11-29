#include "gamepad_view.h"

#include <algorithm>
#include <cstdio>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "gamepad.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_touch.h"
#include "settings.h"

#define TAG "GamepadView"

using namespace ui;
namespace gp = gamepad_pairing;

namespace {

constexpr int kScanSeconds = 12;
constexpr int kRowH = 84;
constexpr int kTouchKeyY = 1250; // raw y past the display: the touch keys (app_main TouchKeyAt)
constexpr int64_t kTestEveryUs = 120 * 1000; // live test redraws at most this often
constexpr int64_t kForgetArmUs = 4 * 1000 * 1000;

void WaitRelease() {
    metalio_touch_point_t p;
    while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10));
}

std::string FoundLabel(const gp::Found& f) { return f.name.empty() ? "(không tên)" : f.name; }

// A rounded button with a label, filled when `primary`.
void Button(const Rect& r, const std::string& label, bool primary, bool enabled = true) {
    RoundFill(r.Inset(-2), 14, kWhite);
    if (primary && enabled) {
        RoundFill(r, 14, kBlack);
        TextMiddle(UiSize::kBodyBold, label, r, true, kWhite, kBlack);
    } else {
        RoundFrame(r, 14, 3, enabled ? kBlack : kRule);
        TextMiddle(UiSize::kBodyBold, label, r, true, enabled ? kBlack : kRule);
    }
}

// A key of the test: filled while held.
void Key(const Rect& r, const std::string& label, bool down, bool round) {
    const int rad = round ? std::min(r.w, r.h) / 2 : 12;
    RoundFill(r.Inset(-2), rad, kWhite);
    if (down) {
        RoundFill(r, rad, kBlack);
        TextMiddle(UiSize::kSmallBold, label, r, true, kWhite, kBlack);
    } else {
        RoundFrame(r, rad, 3, kBlack);
        TextMiddle(UiSize::kSmallBold, label, r, true, kBlack);
    }
}

// A D-pad key with a triangle: dir 0 up, 1 down, 2 left, 3 right.
void Arrow(const Rect& r, int dir, bool down) {
    RoundFill(r.Inset(-2), 12, kWhite);
    const uint8_t ink = down ? kWhite : kBlack, paper = down ? kBlack : kWhite;
    if (down) RoundFill(r, 12, kBlack);
    else RoundFrame(r, 12, 3, kBlack);
    Shape s(r.x, r.y, r.w);
    switch (dir) {
    case 0: s.FillPoly({12, 7, 18, 16, 6, 16}); break;
    case 1: s.FillPoly({6, 8, 18, 8, 12, 17}); break;
    case 2: s.FillPoly({7, 12, 16, 6, 16, 18}); break;
    default: s.FillPoly({8, 6, 17, 12, 8, 18}); break;
    }
    s.Draw(ink, paper);
}

const char* PhaseText(gp::Phase ph, bool remembered) {
    switch (ph) {
    case gp::Phase::kOff: return "Bluetooth chưa bật";
    case gp::Phase::kConnected: return "Đã kết nối";
    case gp::Phase::kScanning: return remembered ? "Chưa kết nối (đang tìm tay cầm khác)" : "Đang tìm…";
    case gp::Phase::kConnecting:
        return remembered ? "Đang chờ tay cầm: bấm một nút để nó kết nối lại" : "Đang kết nối…";
    default: return "Chưa kết nối";
    }
}

} // namespace

void GamepadView::Run() {
    Gamepad& pad = Gamepad::Get();
    const bool was_started = pad.Started();
    note_ = "Đang bật Bluetooth…";
    found_.clear();
    pairing_name_.clear();
    forget_armed_ = false;
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_FULL);

    const bool ok = pad.Start();
    note_ = ok ? "Bật chế độ ghép đôi trên tay cầm (thường giữ nút Pair hoặc Start + một nút), rồi bấm Tìm."
               : "Không bật được Bluetooth.";
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_GRAY);

    // What the screen shows now, to redraw only what changed.
    gp::Phase phase = gp::GetPhase();
    bool remembered = gp::Remembered();
    std::string name = pad.Name();
    std::string error = gp::LastError();
    int battery = gp::Battery();
    uint8_t buttons = pad.Buttons();
    uint32_t raw = gp::RawButtons();
    bool home = gp::HomeHeld();
    std::string report = gp::LastReport();
    size_t found_n = 0;
    size_t found_hid_n = 0;
    bool test_dirty = false;
    int64_t last_test = 0;

    bool was_down[3] = {MetalioKeys_IsDown(0), MetalioKeys_IsDown(1), MetalioKeys_IsDown(2)};
    bool leave = false;
    int64_t last_input = esp_timer_get_time();
    while (!leave) {
        const int64_t now = esp_timer_get_time();
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            last_input = now;
            if (p.raw_y >= kTouchKeyY) {
                WaitRelease();
                leave = p.raw_x < 150;
            } else if (BackButton().Hit(p.start_x, p.start_y, 16)) {
                WaitRelease();
                leave = true;
            } else if (ok && remembered && forget_btn_.Hit(p.start_x, p.start_y, 8)) {
                WaitRelease();
                if (forget_armed_) {
                    forget_armed_ = false;
                    gp::Forget();
                    note_ = "Đã quên tay cầm. Bấm Tìm để ghép tay cầm khác.";
                    DrawScan();
                    Refresh(scan_);
                } else {
                    forget_armed_ = true;
                    forget_armed_at_ = now;
                }
                DrawPaired();
                Refresh(paired_);
            } else if (ok && scan_btn_.Hit(p.start_x, p.start_y, 8)) {
                WaitRelease();
                if (phase == gp::Phase::kScanning) {
                    gp::StopScan();
                    note_ = found_.empty() ? "Không thấy tay cầm nào." : "Chạm một tay cầm để ghép.";
                } else if (gp::StartScan(kScanSeconds)) {
                    found_.clear();
                    found_n = 0;
                    found_hid_n = 0;
                    pairing_name_.clear();
                    note_ = "Đang tìm tay cầm Bluetooth LE ở gần…";
                } else {
                    note_ = "Không tìm được lúc này, thử lại sau.";
                }
                phase = gp::GetPhase();
                DrawScan();
                Refresh(scan_);
            } else {
                int hit = -1;
                for (size_t i = 0; i < rows_.size(); ++i) {
                    if (rows_[i].Hit(p.start_x, p.start_y)) hit = static_cast<int>(i);
                }
                WaitRelease();
                if (ok && hit >= 0 && hit < static_cast<int>(found_.size())) {
                    pairing_name_ = FoundLabel(found_[hit]);
                    gp::Pair(found_[hit]);
                    note_ = "Đang ghép với " + pairing_name_ + "…";
                    DrawScan();
                    Refresh(scan_);
                }
            }
        }

        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) {
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was_down[k]) {
                last_input = now;
                if (k == 0) leave = true; // BOOT: back
            }
            was_down[k] = down;
        }
        // The power key: its click / long press is left for the app.
        if (MetalioKeys_HasPowerClick() || MetalioKeys_IsDown(3)) leave = true;

        if (forget_armed_ && now - forget_armed_at_ > kForgetArmUs) {
            forget_armed_ = false;
            DrawPaired();
            Refresh(paired_);
        }

        // The pairing side changed: the card, and the list with its note.
        const gp::Phase ph = gp::GetPhase();
        const bool rem = gp::Remembered();
        const std::string nm = pad.Name();
        const std::string err = gp::LastError();
        const int bat = gp::Battery();
        if (ph != phase || rem != remembered || nm != name || err != error || bat != battery) {
            if (ph == gp::Phase::kConnected && phase != gp::Phase::kConnected && !pairing_name_.empty()) {
                note_ = "Đã ghép " + pairing_name_ + ". Thử các nút ở trên.";
                pairing_name_.clear();
            } else if (phase == gp::Phase::kScanning && ph != gp::Phase::kScanning && pairing_name_.empty()) {
                note_ = found_.empty() ? "Không thấy tay cầm nào. Kiểm tra chế độ ghép đôi (Bluetooth LE)."
                                       : "Chạm một tay cầm để ghép.";
            }
            if (!err.empty() && err != error) {
                note_ = err;
                pairing_name_.clear();
            }
            phase = ph;
            remembered = rem;
            name = nm;
            error = err;
            battery = bat;
            DrawPaired();
            DrawTest();
            Refresh({0, paired_.y, kW, test_.Bottom() - paired_.y});
            DrawScan();
            Refresh(scan_);
        }
        if (phase == gp::Phase::kScanning) {
            std::vector<gp::Found> f = gp::Results();
            // Redraw on a new device or one turning out to be HID; otherwise keep
            // found_ as drawn, so a tapped row is the device shown there (the
            // order shifts with the signal strength).
            size_t hid_n = 0;
            for (const gp::Found& d : f) hid_n += d.hid ? 1 : 0;
            if (f.size() != found_n || hid_n != found_hid_n) {
                found_n = f.size();
                found_hid_n = hid_n;
                found_ = std::move(f);
                note_ = found_hid_n ? "Đang tìm… chạm một tay cầm để ghép."
                                    : "Đang tìm… tay cầm có thể hiện là \"thiết bị khác\".";
                DrawScan();
                Refresh(scan_);
            }
        }

        // The live button test.
        const uint8_t b = pad.Buttons();
        const uint32_t r = gp::RawButtons();
        const bool h = gp::HomeHeld();
        const std::string rep = gp::LastReport();
        if (b != buttons || r != raw || h != home) last_input = now; // playing counts as input
        if (b != buttons || r != raw || h != home || rep != report) {
            buttons = b;
            raw = r;
            home = h;
            report = rep;
            test_dirty = true;
        }
        if (pad.TakeMenuPress()) test_dirty = true;
        if (test_dirty && now - last_test >= kTestEveryUs) {
            DrawTest();
            Refresh(test_, true);
            test_dirty = false;
            last_test = now;
        }

        if (!leave && now - last_input >= Settings::Get().StandbyAfterUs()) {
            ESP_LOGI(TAG, "idle: leaving");
            leave = true;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    gp::StopScan();
    if (!was_started) pad.Stop(); // the radio off again (the emulator starts it itself)
    for (int i = 0; i < 100 && MetalioKeys_IsDown(0); ++i) vTaskDelay(pdMS_TO_TICKS(20));
}

void GamepadView::DrawAll() {
    metalio_panel_clear();
    StatusBar();
    const int top = Header("Tay cầm", true, "Bluetooth");
    paired_ = {0, top + 8, kW, 205};
    test_ = {0, paired_.Bottom(), kW, 365};
    scan_ = {0, test_.Bottom(), kW, kH - test_.Bottom()};
    DrawPaired();
    DrawTest();
    DrawScan();
}

void GamepadView::DrawPaired() {
    Fill(paired_, kWhite);
    const int y = Section("TAY CẦM ĐÃ GHÉP", paired_.y + 30);
    forget_btn_ = {};
    const bool remembered = gp::Remembered();
    const gp::Phase ph = gp::GetPhase();
    if (!remembered && ph != gp::Phase::kConnected) {
        Text(UiSize::kBody, "Chưa có tay cầm nào.", kPad, y + 50);
        Text(UiSize::kSmall, "Tìm và ghép một tay cầm ở phần dưới.", kPad, y + 90, kInk2);
        return;
    }
    const std::string name = Gamepad::Get().Name();
    forget_btn_ = {kW - kPad - 170, y + 22, 170, 64};
    Text(UiSize::kLargeBold, name.empty() ? "Tay cầm" : name, kPad, y + 50, kBlack, kWhite,
         forget_btn_.x - kPad - 16);
    std::string sub = gp::RememberedAddress();
    const int bat = gp::Battery();
    if (bat >= 0) sub += (sub.empty() ? "" : "  ·  ") + std::string("Pin ") + std::to_string(bat) + "%";
    Text(UiSize::kSmall, sub, kPad, y + 86, kInk2, kWhite, forget_btn_.x - kPad - 16);
    Text(UiSize::kBody, PhaseText(ph, remembered), kPad, y + 128, ph == gp::Phase::kConnected ? kBlack : kInk2,
         kWhite, kW - 2 * kPad);
    if (remembered) Button(forget_btn_, forget_armed_ ? "Quên?" : "Quên", forget_armed_);
}

void GamepadView::DrawTest() {
    Fill(test_, kWhite);
    Gamepad& pad = Gamepad::Get();
    const bool on = pad.Connected();
    const int y = Section("THỬ NÚT", test_.y + 20);
    const uint8_t b = pad.Buttons();
    // D-pad: a cross of four keys.
    const int c = 72, cx = kPad + c + c / 2, cy = y + 30 + c + c / 2;
    Arrow({cx - c / 2, cy - c / 2 - c, c, c}, 0, b & Gamepad::kUp);
    Arrow({cx - c / 2, cy + c / 2, c, c}, 1, b & Gamepad::kDown);
    Arrow({cx - c / 2 - c, cy - c / 2, c, c}, 2, b & Gamepad::kLeft);
    Arrow({cx + c / 2, cy - c / 2, c, c}, 3, b & Gamepad::kRight);
    // B and A as on a Game Boy, A higher at the right.
    const int r = 46, ax = kW - kPad - r - 10, bx = ax - 2 * r - 40;
    Key({ax - r, cy - r - 30, 2 * r, 2 * r}, "A", b & Gamepad::kA, true);
    Key({bx - r, cy - r + 20, 2 * r, 2 * r}, "B", b & Gamepad::kB, true);
    // Select, Start and Home in the middle.
    const int mx = (cx + c / 2 + c + bx - r) / 2;
    Key({mx - 130, cy + c / 2 + 40, 120, 44}, "Select", b & Gamepad::kSelect, false);
    Key({mx + 10, cy + c / 2 + 40, 120, 44}, "Start", b & Gamepad::kStart, false);
    Key({mx - 32, cy - c / 2 - 40, 64, 64}, "Home", gp::HomeHeld(), true);

    int ty = cy + c / 2 + c + 34;
    if (!on) {
        Text(UiSize::kSmall, "Kết nối một tay cầm để thử các nút.", kPad, ty, kInk2);
        return;
    }
    std::string held = "Nút HID:";
    const uint32_t raw = gp::RawButtons();
    for (int i = 0; i < 32; ++i) {
        if (raw & (1u << i)) held += " " + std::to_string(i + 1);
    }
    if (raw == 0) held += " –";
    Text(UiSize::kSmall, held, kPad, ty, kInk2, kWhite, kW - 2 * kPad);
    const std::string rep = gp::LastReport();
    if (!rep.empty()) Text(UiSize::kCaption, "Báo cáo " + rep, kPad, ty + 28, kInk3, kWhite, kW - 2 * kPad);
}

void GamepadView::DrawScan() {
    Fill(scan_, kWhite);
    const int y = Section("TÌM TAY CẦM", scan_.y + 20);
    const bool scanning = gp::GetPhase() == gp::Phase::kScanning;
    scan_btn_ = {kPad, y + 18, 200, 64};
    Button(scan_btn_, scanning ? "Dừng" : "Tìm", !scanning, Gamepad::Get().Started());
    const int note_x = scan_btn_.Right() + 20;
    int ny = y + 40;
    for (const std::string& line : Wrap(UiSize::kSmall, note_, kW - note_x - kPad, 3)) {
        Text(UiSize::kSmall, line, note_x, ny, kInk2);
        ny += LineHeight(UiSize::kSmall);
    }
    rows_.clear();
    int ry = std::max(scan_btn_.Bottom(), ny) + 20;
    const int bottom = kH - 70;
    for (const gp::Found& f : found_) {
        if (ry + kRowH > bottom) break;
        const Rect row{kPad, ry, kW - 2 * kPad, kRowH};
        rows_.push_back(row);
        HLine(kPad, ry, kW - 2 * kPad);
        Text(UiSize::kBodyBold, FoundLabel(f), kPad, ry + 38, kBlack, kWhite, kW - 2 * kPad - 120);
        Text(UiSize::kSmall, gp::AddrText(f.addr) + (f.hid ? "  ·  tay cầm" : "  ·  thiết bị khác"), kPad, ry + 70,
             kInk2);
        TextRight(UiSize::kSmall, std::to_string(f.rssi) + " dBm", kW - kPad, ry + 38, kInk2);
        TextRight(UiSize::kSmallBold, "Ghép ›", kW - kPad, ry + 70);
        ry += kRowH;
    }
    if (!found_.empty()) HLine(kPad, ry, kW - 2 * kPad);
    int fy = bottom + 18;
    for (const std::string& line :
         Wrap(UiSize::kCaption, "Hỗ trợ tay cầm Bluetooth LE (8BitDo, Xbox Series, tay cầm BLE phổ thông). "
                                "Tay cầm PS4 / Switch Pro (Bluetooth Classic) chưa hỗ trợ.",
              kW - 2 * kPad, 2)) {
        Text(UiSize::kCaption, line, kPad, fy, kInk3);
        fy += LineHeight(UiSize::kCaption);
    }
}

void GamepadView::Refresh(const Rect& r, bool fast) {
    const int y = std::max(0, r.y), h = std::min(kH, r.Bottom()) - y;
    if (h <= 0) return;
    metalio_panel_refresh_area(fast ? METALIO_REFRESH_FAST : METALIO_REFRESH_GRAY, 0, y, kW, h);
}
