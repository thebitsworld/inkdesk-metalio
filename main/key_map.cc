#include "key_map.h"

#include <cstdio>

#include <nvs.h>

namespace {

constexpr const char* kNamespace = "keys";

} // namespace

KeyMap& KeyMap::Get() {
    static KeyMap k;
    return k;
}

void KeyMap::Defaults() {
    // As before this screen: the volume keys turn pages (which one forward
    // from "Phím âm lượng"), held they step chapters; BOOT leaves the book;
    // power switches the light; the touch keys: back (held: Hôm nay), left, right.
    const Action fwd = kNextPage, back = kPrevPage;
    short_[kVolDown] = vol_down_forward_ ? fwd : back;
    short_[kVolUp] = vol_down_forward_ ? back : fwd;
    long_[kVolDown] = hold_steps_ ? (vol_down_forward_ ? kNextChapter : kPrevChapter) : kNone;
    long_[kVolUp] = hold_steps_ ? (vol_down_forward_ ? kPrevChapter : kNextChapter) : kNone;
    short_[kBoot] = kLeaveBook;
    long_[kBoot] = kNone;
    short_[kPower] = kToggleLight;
    long_[kPower] = kNone;
    short_[kTouchHome] = kLeaveBook; // the owner's layout: back, held: Hôm nay
    long_[kTouchHome] = kHome;
    short_[kTouchPrev] = kPrevPage;
    long_[kTouchPrev] = kPrevChapter;
    short_[kTouchNext] = kNextPage;
    long_[kTouchNext] = kNextChapter;
    edge_left_ = edge_right_ = true;
    haptic_ = 0;
    touch_haptic_ = 0;
}

void KeyMap::Load(bool vol_down_forward, bool hold_steps_chapters) {
    vol_down_forward_ = vol_down_forward;
    hold_steps_ = hold_steps_chapters;
    Defaults();
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return;
    char key[8];
    for (int i = 0; i < kInputCount; ++i) {
        uint8_t v = 0;
        snprintf(key, sizeof(key), "s%d", i);
        if (nvs_get_u8(h, key, &v) == ESP_OK && v < kActionCount) short_[i] = static_cast<Action>(v);
        snprintf(key, sizeof(key), "l%d", i);
        if (nvs_get_u8(h, key, &v) == ESP_OK && v < kActionCount) long_[i] = static_cast<Action>(v);
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, "edgel", &v) == ESP_OK) edge_left_ = v != 0;
    if (nvs_get_u8(h, "edger", &v) == ESP_OK) edge_right_ = v != 0;
    if (nvs_get_u8(h, "haptic", &v) == ESP_OK && v <= 3) haptic_ = v;
    if (nvs_get_u8(h, "thaptic", &v) == ESP_OK && v <= 3) touch_haptic_ = v;
    nvs_close(h);
}

void KeyMap::Save() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    char key[8];
    for (int i = 0; i < kInputCount; ++i) {
        snprintf(key, sizeof(key), "s%d", i);
        nvs_set_u8(h, key, short_[i]);
        snprintf(key, sizeof(key), "l%d", i);
        nvs_set_u8(h, key, long_[i]);
    }
    nvs_set_u8(h, "edgel", edge_left_);
    nvs_set_u8(h, "edger", edge_right_);
    nvs_set_u8(h, "haptic", static_cast<uint8_t>(haptic_));
    nvs_set_u8(h, "thaptic", static_cast<uint8_t>(touch_haptic_));
    nvs_commit(h);
    nvs_close(h);
}

void KeyMap::Set(Input in, bool long_press, Action a) {
    if (in < 0 || in >= kInputCount || a >= kActionCount || (long_press && !HasLong(in))) return;
    (long_press ? long_ : short_)[in] = a;
    Save();
}

void KeyMap::Reset() {
    Defaults();
    Save();
}

void KeyMap::SetEdgeBrightness(bool on) {
    edge_left_ = on;
    Save();
}

void KeyMap::SetHaptic(int level) {
    haptic_ = level < 0 ? 0 : (level > 3 ? 3 : level);
    Save();
}

void KeyMap::SetTouchHaptic(int level) {
    touch_haptic_ = level < 0 ? 0 : (level > 3 ? 3 : level);
    Save();
}

void KeyMap::SetEdgeWarmth(bool on) {
    edge_right_ = on;
    Save();
}

const char* KeyMap::InputName(Input in) {
    switch (in) {
    case kVolUp: return "Âm lượng +";
    case kVolDown: return "Âm lượng −";
    case kBoot: return "Phím bên (AI)";
    case kPower: return "Nút nguồn";
    case kTouchHome: return "Phím chạm trái";
    case kTouchPrev: return "Phím chạm giữa";
    case kTouchNext: return "Phím chạm phải";
    case kInputCount: break;
    }
    return "";
}

const char* KeyMap::ActionName(Action a) {
    switch (a) {
    case kNone: return "Không làm gì";
    case kNextPage: return "Trang sau";
    case kPrevPage: return "Trang trước";
    case kNextChapter: return "Chương sau";
    case kPrevChapter: return "Chương trước";
    case kToggleLight: return "Bật/tắt đèn";
    case kQuickPanel: return "Bảng nhanh";
    case kReaderMenu: return "Menu đọc";
    case kContents: return "Mục lục";
    case kBookmark: return "Đánh dấu trang";
    case kSearch: return "Tìm trong sách";
    case kSync: return "Đồng bộ KOReader";
    case kHome: return "Về Hôm nay";
    case kLibrary: return "Về Thư viện";
    case kDesk: return "Mở Desk";
    case kSleep: return "Nghỉ ngay";
    case kCleanScreen: return "Làm sạch màn hình";
    case kFontBigger: return "Chữ to hơn";
    case kFontSmaller: return "Chữ nhỏ hơn";
    case kLeaveBook: return "Rời sách (quay lại)";
    case kActionCount: break;
    }
    return "";
}
