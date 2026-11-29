// Bluetooth gamepad: the ESP32-S31's own BLE controller with the NimBLE host
// and ESP-IDF's HID host (esp_hidh, HID over GATT). See gamepad.h and
// gamepad_pairing.h.
//
// Tasks:
//  - "nimble_host" (nimble_port_freertos_init): the NimBLE host; the scan
//    callback (OnDisc) runs there.
//  - "esp_hidh_events" (esp_hidh_init): OPEN / INPUT / CLOSE / BATTERY events
//    (OnHidEvent): parses the report map once, then every report into the
//    Game Boy bits, stored atomically for the UI task.
//  - "gamepad" (ManagerTask): the blocking esp_hidh_dev_open (up to 30 s per
//    try) for Pair and for reconnecting the remembered pad, and the NVS write
//    once the pad is bonded. Internal stack (NVS writes disable the cache).
//
// Classic Bluetooth HID (PS4, Switch Pro) is not supported: on this IDF it
// needs Bluedroid (BR/EDR + BLE, much more RAM and flash) instead of NimBLE.
//
// NVS namespace "gamepad": "addr" (6-byte blob, NimBLE order, the identity
// address once bonded), "type" (u8, BLE address type), "name" (string).
// Bonding keys are kept by NimBLE itself (CONFIG_BT_NIMBLE_NVS_PERSIST).

#include "gamepad.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include <esp_hidh.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "host/ble_store.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "gamepad_pairing.h"

extern "C" void ble_store_config_init(void);

#define TAG "Gamepad"

namespace {

constexpr const char* kNvsNs = "gamepad";
constexpr uint16_t kHidUuid = 0x1812;
constexpr int kMaxSlots = 8;    // reports remembered per pad (map, id)
constexpr int kMaxFound = 24;   // scan results kept
constexpr int kReportShow = 20; // bytes of the last report kept for the screen

using gamepad_pairing::Found;
using gamepad_pairing::Phase;

// ---- HID report descriptor --------------------------------------------------

struct Field {
    uint8_t map = 0;
    uint8_t report_id = 0;
    uint16_t bit = 0; // offset in the report (the report ID byte excluded)
    uint8_t size = 0; // bits per item
    uint8_t count = 0;
    bool array = false;
    bool is_signed = false;
    int32_t lmin = 0, lmax = 0;
    std::vector<uint32_t> usages; // page << 16 | id; variable: per item (last repeats); array: index from lmin
};

struct Layout {
    std::vector<Field> fields;
    int buttons = 0; // highest HID button usage seen
};

// Parses one report map into `out` (fields of the Input items only).
void ParseMap(const uint8_t* d, size_t len, uint8_t map, Layout* out) {
    struct Global {
        uint16_t page = 0;
        int32_t lmin = 0, lmax = 0;
        uint32_t lmax_raw = 0;
        uint8_t lmax_bytes = 0;
        uint8_t size = 0, count = 0, id = 0;
    } g;
    Global stack[4];
    int depth = 0;
    std::vector<uint32_t> usages;
    uint32_t umin = 0, umax = 0;
    bool range = false;
    std::vector<uint16_t> offset(256, 0);

    size_t i = 0;
    while (i < len) {
        const uint8_t b = d[i++];
        if (b == 0xFE) { // long item
            if (i + 1 >= len) break;
            i += 2 + d[i];
            continue;
        }
        const int n = (b & 3) == 3 ? 4 : (b & 3);
        if (i + n > len) break;
        uint32_t u = 0;
        for (int k = 0; k < n; ++k) u |= static_cast<uint32_t>(d[i + k]) << (8 * k);
        int32_t s = static_cast<int32_t>(u);
        if (n == 1) s = static_cast<int8_t>(u);
        else if (n == 2) s = static_cast<int16_t>(u);
        i += n;
        const int type = (b >> 2) & 3, tag = b >> 4;
        auto full = [&](uint32_t v) { return n == 4 ? v : (static_cast<uint32_t>(g.page) << 16) | (v & 0xFFFF); };
        if (type == 1) { // global
            switch (tag) {
            case 0x0: g.page = static_cast<uint16_t>(u); break;
            case 0x1: g.lmin = s; break;
            case 0x2: g.lmax = s; g.lmax_raw = u; g.lmax_bytes = n; break;
            case 0x7: g.size = static_cast<uint8_t>(u); break;
            case 0x8: g.id = static_cast<uint8_t>(u); break;
            case 0x9: g.count = static_cast<uint8_t>(u); break;
            case 0xA: if (depth < 4) stack[depth++] = g; break;
            case 0xB: if (depth > 0) g = stack[--depth]; break;
            default: break;
            }
        } else if (type == 2) { // local
            switch (tag) {
            case 0x0: if (usages.size() < 64) usages.push_back(full(u)); break;
            case 0x1: umin = full(u); range = true; break;
            case 0x2: umax = full(u); range = true; break;
            default: break;
            }
        } else if (type == 0) { // main
            if (tag == 0x8 && g.size > 0 && g.size <= 32 && g.count > 0) { // Input
                const bool constant = u & 1;
                const bool variable = u & 2;
                if (!constant) {
                    Field f;
                    f.map = map;
                    f.report_id = g.id;
                    f.bit = offset[g.id];
                    f.size = g.size;
                    f.count = g.count;
                    f.array = !variable;
                    f.lmin = g.lmin;
                    f.lmax = g.lmax;
                    f.is_signed = g.lmin < 0;
                    // 0..65535 written as 2 bytes reads as -1 when sign-extended.
                    if (g.lmin >= 0 && g.lmax < g.lmin) f.lmax = static_cast<int32_t>(g.lmax_raw);
                    if (f.lmin == 0 && f.lmax == 0) f.lmax = g.size >= 31 ? 0x7FFFFFFF : (1 << g.size) - 1;
                    f.usages = usages;
                    if (range && umax >= umin && umax - umin < 256) {
                        for (uint32_t x = umin; x <= umax && f.usages.size() < 256; ++x) f.usages.push_back(x);
                    }
                    for (uint32_t x : f.usages) {
                        if ((x >> 16) == 0x09) out->buttons = std::max(out->buttons, static_cast<int>(x & 0xFFFF));
                    }
                    if (!f.usages.empty()) out->fields.push_back(std::move(f));
                }
                offset[g.id] = static_cast<uint16_t>(offset[g.id] + g.size * g.count);
            }
            usages.clear();
            umin = umax = 0;
            range = false;
        }
    }
}

uint32_t Bits(const uint8_t* data, size_t len, unsigned bit, unsigned size) {
    uint32_t v = 0;
    for (unsigned k = 0; k < size; ++k) {
        const unsigned at = bit + k;
        if (at / 8 >= len) break;
        if (data[at / 8] & (1u << (at % 8))) v |= 1u << k;
    }
    return v;
}

// What one report says, before the Game Boy mapping.
struct PadState {
    bool up = false, down = false, left = false, right = false;
    bool home = false, select = false, start = false, a = false, b = false; // from non-button usages
    uint32_t buttons = 0; // bit n-1: HID button n
    bool x_seen = false, y_seen = false;
};

void Hat(PadState* p, int32_t v, int32_t lmin, int32_t lmax) {
    const int32_t n = v - lmin, range = lmax - lmin + 1;
    if (range == 4) { // four-way hats: up, right, down, left
        if (n == 0) p->up = true;
        else if (n == 1) p->right = true;
        else if (n == 2) p->down = true;
        else if (n == 3) p->left = true;
        return;
    }
    if (n < 0 || n > 7) return; // the null state
    p->up |= n == 0 || n == 1 || n == 7;
    p->right |= n >= 1 && n <= 3;
    p->down |= n >= 3 && n <= 5;
    p->left |= n >= 5 && n <= 7;
}

void Axis(bool* low, bool* high, int32_t v, int32_t lmin, int32_t lmax) {
    const int64_t center = (static_cast<int64_t>(lmin) + lmax) / 2;
    const int64_t dead = (static_cast<int64_t>(lmax) - lmin) / 4; // half of the half-range
    if (dead <= 0) return;
    if (v < center - dead) *low = true;
    if (v > center + dead) *high = true;
}

// A usage held down (buttons, keys, consumer controls, D-pad usages).
void Press(PadState* p, uint32_t usage) {
    const uint16_t page = usage >> 16, id = usage & 0xFFFF;
    if (page == 0x09) {
        if (id >= 1 && id <= 32) p->buttons |= 1u << (id - 1);
    } else if (page == 0x01) {
        if (id == 0x90) p->up = true;
        else if (id == 0x91) p->down = true;
        else if (id == 0x92) p->right = true;
        else if (id == 0x93) p->left = true;
        else if (id == 0x85) p->home = true; // System Main Menu
    } else if (page == 0x0C) {
        if (id == 0x223) p->home = true;        // AC Home (Xbox Guide on newer firmware)
        else if (id == 0x224) p->select = true; // AC Back
        else if (id == 0x40) p->start = true;   // Menu
    } else if (page == 0x07) { // keyboards (8BitDo keyboard mode, cheap "gamepads")
        switch (id) {
        case 0x52: case 0x06: p->up = true; break;     // Up, C
        case 0x51: case 0x07: p->down = true; break;   // Down, D
        case 0x50: case 0x08: p->left = true; break;   // Left, E
        case 0x4F: case 0x09: p->right = true; break;  // Right, F
        case 0x0A: case 0x1B: p->a = true; break;      // G (8BitDo A), X
        case 0x0D: case 0x1D: p->b = true; break;      // J (8BitDo B), Z
        case 0x11: case 0x2C: p->select = true; break; // N (8BitDo Select), Space
        case 0x12: case 0x28: p->start = true; break;  // O (8BitDo Start), Enter
        case 0x29: p->home = true; break;              // Esc
        default: break;
        }
    }
}

void Evaluate(const Layout& lay, uint8_t map, uint8_t id, const uint8_t* data, size_t len, PadState* p) {
    for (const Field& f : lay.fields) {
        if (f.map != map || f.report_id != id) continue;
        for (int k = 0; k < f.count; ++k) {
            const unsigned bit = f.bit + k * f.size;
            if ((bit + f.size + 7) / 8 > len) break;
            uint32_t raw = Bits(data, len, bit, f.size);
            int32_t v = static_cast<int32_t>(raw);
            if (f.is_signed && f.size < 32 && (raw & (1u << (f.size - 1)))) v = static_cast<int32_t>(raw | ~((1u << f.size) - 1));
            if (f.array) {
                if (v < f.lmin || v > f.lmax) continue;
                const size_t idx = static_cast<size_t>(v - f.lmin);
                if (idx >= f.usages.size()) continue;
                const uint32_t usage = f.usages[idx];
                if ((usage & 0xFFFF) == 0) continue; // "no event"
                Press(p, usage);
                continue;
            }
            const uint32_t usage = f.usages[std::min<size_t>(k, f.usages.size() - 1)];
            const uint16_t page = usage >> 16, uid = usage & 0xFFFF;
            if (page == 0x01 && uid == 0x30) {
                if (!p->x_seen) Axis(&p->left, &p->right, v, f.lmin, f.lmax); // the first stick only
                p->x_seen = true;
            } else if (page == 0x01 && uid == 0x31) {
                if (!p->y_seen) Axis(&p->up, &p->down, v, f.lmin, f.lmax);
                p->y_seen = true;
            } else if (page == 0x01 && uid == 0x39) {
                Hat(p, v, f.lmin, f.lmax);
            } else if (v != 0 && f.size == 1) {
                Press(p, usage);
            } else if (v != 0 && page == 0x01 && uid >= 0x90 && uid <= 0x93) {
                Press(p, usage);
            }
        }
    }
}

// Reports nobody described (no report map, or a report ID it lacks): a boot
// keyboard report, else the common cheap layout (X, Y, buttons).
void Fallback(esp_hid_usage_t usage, const uint8_t* data, size_t len, PadState* p, bool* generic) {
    if (usage == ESP_HID_USAGE_KEYBOARD || (len == 8 && data[1] == 0)) {
        for (size_t k = 2; k < 8 && k < len; ++k) {
            if (data[k] > 3) Press(p, 0x070000u | data[k]);
        }
        return;
    }
    if (len < 3) return;
    *generic = true;
    Axis(&p->left, &p->right, data[0], 0, 255);
    Axis(&p->up, &p->down, data[1], 0, 255);
    p->buttons = data[2] | (len > 3 ? data[3] << 8 : 0);
}

uint8_t ToGameBoy(const PadState& p, int buttons, bool* home) {
    auto btn = [&](int n) { return (p.buttons >> (n - 1)) & 1; };
    uint8_t gb = 0;
    if (p.right) gb |= Gamepad::kRight;
    if (p.left) gb |= Gamepad::kLeft;
    if (p.up) gb |= Gamepad::kUp;
    if (p.down) gb |= Gamepad::kDown;
    bool a = p.a, b = p.b, sel = p.select, start = p.start;
    *home = p.home;
    if (buttons >= 13) {
        // Android / Linux gamepad order (Xbox BLE, 8BitDo, most BLE pads): 1 South,
        // 2 East, 4 North, 5 West, 11 Select/View, 12 Start/Menu, 13 Home/Guide.
        // By position as on a Game Boy: A right/top, B bottom/left.
        a |= btn(2) || btn(4);
        b |= btn(1) || btn(5);
        sel |= btn(11);
        start |= btn(12);
        *home |= btn(13);
    } else {
        // DirectInput-style pads: 1 left, 2 bottom, 3 right, 4 top, 9 Select, 10 Start.
        a |= btn(3) || btn(4);
        b |= btn(2) || btn(1);
        sel |= btn(9);
        start |= btn(10);
    }
    if (a) gb |= Gamepad::kA;
    if (b) gb |= Gamepad::kB;
    if (sel) gb |= Gamepad::kSelect;
    if (start) gb |= Gamepad::kStart;
    return gb;
}

// ---- State ------------------------------------------------------------------

struct Slot {
    bool used = false;
    uint8_t map = 0;
    uint16_t id = 0;
    uint8_t gb = 0;
    bool home = false;
    uint32_t raw = 0;
};

struct SavedPad {
    bool valid = false;
    uint8_t addr[6] = {};
    uint8_t type = 0;
    std::string name;
};

struct State {
    std::atomic<bool> started{false};
    std::atomic<bool> connected{false};
    std::atomic<uint8_t> buttons{0};
    std::atomic<uint32_t> raw{0};
    std::atomic<bool> home{false};
    std::atomic<bool> menu_press{false};
    std::atomic<int> battery{-1};
    std::atomic<bool> scanning{false};
    std::atomic<bool> connecting{false};
    std::atomic<bool> run{false};      // the manager task keeps going
    std::atomic<bool> task_done{true}; // the manager task has ended
    std::atomic<bool> hidh_inited{false};

    std::mutex mu; // everything below
    esp_hidh_dev_t* dev = nullptr;
    Layout layout;
    Slot slots[kMaxSlots];
    SavedPad mem;
    std::string live_name; // of the connected pad
    std::vector<Found> found;
    bool pair_pending = false;
    Found pair_target;
    std::string error;
    uint8_t report[kReportShow] = {};
    size_t report_len = 0;
    uint16_t report_id = 0;
    TaskHandle_t task = nullptr;
};

State& S() {
    static State* s = new State(); // never destroyed: the BT tasks may outlive static destructors
    return *s;
}

void LoadRemembered() {
    State& s = S();
    SavedPad r;
    nvs_handle_t h;
    if (nvs_open(kNvsNs, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof(r.addr);
        char name[64] = {};
        size_t nn = sizeof(name);
        if (nvs_get_blob(h, "addr", r.addr, &n) == ESP_OK && n == 6 && nvs_get_u8(h, "type", &r.type) == ESP_OK) {
            r.valid = true;
            if (nvs_get_str(h, "name", name, &nn) == ESP_OK) r.name = name;
        }
        nvs_close(h);
    }
    std::lock_guard<std::mutex> lock(s.mu);
    s.mem = r;
}

void StoreRemembered(const SavedPad& r) {
    nvs_handle_t h;
    if (nvs_open(kNvsNs, NVS_READWRITE, &h) != ESP_OK) return;
    if (r.valid) {
        nvs_set_blob(h, "addr", r.addr, 6);
        nvs_set_u8(h, "type", r.type);
        nvs_set_str(h, "name", r.name.substr(0, 60).c_str());
    } else {
        nvs_erase_all(h);
    }
    nvs_commit(h);
    nvs_close(h);
}

void ClearInput() {
    State& s = S();
    s.buttons = 0;
    s.raw = 0;
    s.home = false;
    for (Slot& sl : s.slots) sl = Slot{};
}

// ---- esp_hidh events (the "esp_hidh_events" task) ---------------------------

void OnInput(esp_hidh_dev_t* dev, esp_hid_usage_t usage, uint8_t map, uint16_t id, const uint8_t* data, size_t len) {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    if (dev != s.dev) return;
    s.report_len = std::min<size_t>(len, kReportShow);
    memcpy(s.report, data, s.report_len);
    s.report_id = id;

    PadState p;
    bool described = false;
    for (const Field& f : s.layout.fields) {
        if (f.map == map && f.report_id == id) {
            described = true;
            break;
        }
    }
    int buttons = s.layout.buttons;
    if (described) {
        Evaluate(s.layout, map, static_cast<uint8_t>(id), data, len, &p);
    } else if (s.layout.fields.empty()) {
        bool generic = false;
        Fallback(usage, data, len, &p, &generic);
        if (generic) buttons = 12;
    } else {
        return; // a report the map knows nothing to use in (vendor data)
    }
    bool home = false;
    const uint8_t gb = ToGameBoy(p, buttons, &home);

    Slot* slot = nullptr;
    for (Slot& sl : s.slots) {
        if (sl.used && sl.map == map && sl.id == id) slot = &sl;
    }
    for (Slot& sl : s.slots) {
        if (!slot && !sl.used) slot = &sl;
    }
    if (!slot) slot = &s.slots[0];
    *slot = Slot{true, map, id, gb, home, p.buttons};

    uint8_t all = 0;
    uint32_t raw = 0;
    bool any_home = false;
    for (const Slot& sl : s.slots) {
        if (!sl.used) continue;
        all |= sl.gb;
        raw |= sl.raw;
        any_home |= sl.home;
    }
    if (any_home && !s.home) s.menu_press = true;
    s.home = any_home;
    s.raw = raw;
    s.buttons = all;
}

void OnHidEvent(void*, esp_event_base_t, int32_t id, void* event_data) {
    State& s = S();
    auto* p = static_cast<esp_hidh_event_data_t*>(event_data);
    switch (static_cast<esp_hidh_event_t>(id)) {
    case ESP_HIDH_OPEN_EVENT: {
        if (p->open.status != ESP_OK || !p->open.dev) break;
        Layout lay;
        size_t num = 0;
        esp_hid_raw_report_map_t* maps = nullptr;
        if (esp_hidh_dev_report_maps_get(p->open.dev, &num, &maps) == ESP_OK && maps) {
            for (size_t m = 0; m < num; ++m) ParseMap(maps[m].data, maps[m].len, static_cast<uint8_t>(m), &lay);
        }
        const char* name = esp_hidh_dev_name_get(p->open.dev);
        ESP_LOGI(TAG, "open: %s, %u maps, %u input fields, %d buttons", name ? name : "?", static_cast<unsigned>(num),
                 static_cast<unsigned>(lay.fields.size()), lay.buttons);
        std::lock_guard<std::mutex> lock(s.mu);
        s.dev = p->open.dev;
        s.layout = std::move(lay);
        s.live_name = name ? name : "";
        s.report_len = 0;
        ClearInput();
        s.connected = true;
        break;
    }
    case ESP_HIDH_INPUT_EVENT:
        if (p->input.data) OnInput(p->input.dev, p->input.usage, p->input.map_index, p->input.report_id, p->input.data,
                                   p->input.length);
        break;
    case ESP_HIDH_BATTERY_EVENT:
        s.battery = p->battery.level;
        break;
    case ESP_HIDH_CLOSE_EVENT: {
        ESP_LOGI(TAG, "close (reason %d)", p->close.reason);
        std::lock_guard<std::mutex> lock(s.mu);
        if (p->close.dev == s.dev) { // freed by esp_hidh after this callback
            s.dev = nullptr;
            s.layout = Layout{};
            s.connected = false;
            s.battery = -1;
            ClearInput();
        }
        if (s.task) xTaskNotifyGive(s.task); // reconnect
        break;
    }
    default:
        break;
    }
}

// ---- Scanning (the NimBLE host task) ----------------------------------------

int OnDisc(struct ble_gap_event* ev, void*) {
    State& s = S();
    if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        s.scanning = false;
        return 0;
    }
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;
    const ble_gap_disc_desc& d = ev->disc;
    // A field NimBLE does not like stops the parse but keeps what came before
    // it: use that rather than drop the packet (some pads send odd fields).
    ble_hs_adv_fields f;
    memset(&f, 0, sizeof(f));
    ble_hs_adv_parse_fields(&f, d.data, d.length_data);
    bool hid = false;
    for (int i = 0; f.uuids16 && i < f.num_uuids16; ++i) hid |= ble_uuid_u16(&f.uuids16[i].u) == kHidUuid;
    // Appearance 0x03C0..0x03C9: HID (keyboard, mouse, joystick, gamepad, …).
    if (f.appearance_is_present && (f.appearance >> 6) == 0x0F) hid = true;
    std::string name;
    if (f.name && f.name_len) name.assign(reinterpret_cast<const char*>(f.name), f.name_len);

    std::lock_guard<std::mutex> lock(s.mu);
    for (Found& r : s.found) {
        if (memcmp(r.addr, d.addr.val, 6) == 0) { // seen: a scan response may bring the name or the HID mark
            if (r.name.empty() && !name.empty()) r.name = name;
            r.hid = r.hid || hid;
            r.rssi = d.rssi;
            return 0;
        }
    }
    // Many pads advertise only a name (and maker data), no HID service or
    // appearance: list every named device too, HID ones first (Results).
    // Nameless non-HID ones (phones, beacons) stay out.
    if (!hid && name.empty()) return 0;
    if (static_cast<int>(s.found.size()) >= kMaxFound) {
        if (!hid) return 0;
        // Full: a HID device takes the place of the weakest non-HID one.
        auto weakest = s.found.end();
        for (auto it = s.found.begin(); it != s.found.end(); ++it) {
            if (!it->hid && (weakest == s.found.end() || it->rssi < weakest->rssi)) weakest = it;
        }
        if (weakest == s.found.end()) return 0;
        s.found.erase(weakest);
    }
    Found r;
    r.name = name;
    r.hid = hid;
    memcpy(r.addr, d.addr.val, 6);
    r.addr_type = d.addr.type;
    r.rssi = d.rssi;
    s.found.push_back(r);
    ESP_LOGI(TAG, "seen %s \"%s\" type %u rssi %d%s", gamepad_pairing::AddrText(r.addr).c_str(), name.c_str(),
             static_cast<unsigned>(r.addr_type), r.rssi, hid ? " HID" : "");
    return 0;
}

void CancelConnect() {
    if (ble_gap_conn_active()) ble_gap_conn_cancel();
}

// ---- The manager task -------------------------------------------------------

// One connection attempt (blocks up to ~30 s). True once open.
bool Connect(const uint8_t addr[6], uint8_t type, bool pairing, const std::string& name) {
    State& s = S();
    if (!pairing) {
        std::lock_guard<std::mutex> lock(s.mu);
        if (s.pair_pending) return false; // Pair() came in: that first
    }
    s.connecting = true;
    uint8_t bda[6];
    memcpy(bda, addr, 6);
    esp_hidh_dev_t* dev = esp_hidh_dev_open(bda, ESP_HID_TRANSPORT_BLE, type);
    s.connecting = false;
    if (!dev) return false;
    if (!s.run) {
        esp_hidh_dev_close(dev);
        return false;
    }
    // Wait for the bond (Just Works), then remember the identity address
    // (the pad may advertise with a resolvable private address).
    SavedPad r;
    r.valid = true;
    memcpy(r.addr, addr, 6);
    r.type = type;
    bool bonded = false;
    for (int i = 0; i < 80 && s.run && esp_hidh_dev_exists(dev); ++i) {
        ble_addr_t peer;
        peer.type = type;
        memcpy(peer.val, addr, 6);
        ble_gap_conn_desc desc;
        if (ble_gap_conn_find_by_addr(&peer, &desc) == 0 && desc.sec_state.bonded) {
            memcpy(r.addr, desc.peer_id_addr.val, 6);
            r.type = desc.peer_id_addr.type;
            bonded = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (pairing && bonded && esp_hidh_dev_exists(dev)) {
        // esp_hidh subscribed to the input reports during discovery, before
        // the link was encrypted: many pads refuse that, so the connection
        // stands but no button ever arrives (seen on the owner's pad: the
        // test showed nothing until a later reconnect in the game). Connect
        // once more on the bonded, encrypted link; the manager does that as
        // soon as the close lands.
        ESP_LOGI(TAG, "bonded: reconnecting so the input reports are subscribed encrypted");
        esp_hidh_dev_close(dev);
        for (int i = 0; i < 60 && s.connected; ++i) vTaskDelay(pdMS_TO_TICKS(50));
    }
    {
        std::lock_guard<std::mutex> lock(s.mu);
        r.name = !name.empty() ? name : !s.live_name.empty() ? s.live_name : s.mem.name;
        const bool same = s.mem.valid && memcmp(s.mem.addr, r.addr, 6) == 0 && s.mem.type == r.type &&
                          s.mem.name == r.name;
        if (same && !pairing) return true;
        s.mem = r;
    }
    StoreRemembered(r);
    ESP_LOGI(TAG, "remembered %s", gamepad_pairing::AddrText(r.addr).c_str());
    return true;
}

void ManagerTask(void*) {
    State& s = S();
    int failures = 0;
    while (s.run) {
        bool pair = false;
        Found target;
        SavedPad mem;
        {
            std::lock_guard<std::mutex> lock(s.mu);
            if (s.pair_pending) {
                pair = true;
                target = s.pair_target;
                s.pair_pending = false;
            }
            mem = s.mem;
        }
        if (pair) {
            // One connection at a time: drop the pad connected now, and the
            // bond of the one remembered before if it is another pad.
            {
                std::lock_guard<std::mutex> lock(s.mu);
                if (s.dev && esp_hidh_dev_exists(s.dev)) esp_hidh_dev_close(s.dev);
            }
            for (int i = 0; i < 60 && s.connected; ++i) vTaskDelay(pdMS_TO_TICKS(50));
            if (mem.valid && memcmp(mem.addr, target.addr, 6) != 0) {
                ble_addr_t a;
                a.type = mem.type;
                memcpy(a.val, mem.addr, 6);
                ble_store_util_delete_peer(&a);
            }
            if (Connect(target.addr, target.addr_type, true, target.name)) {
                failures = 0;
            } else if (s.run) {
                std::lock_guard<std::mutex> lock(s.mu);
                s.error = "Không kết nối được. Bật chế độ ghép đôi trên tay cầm rồi thử lại.";
            }
        } else if (mem.valid && !s.connected && !s.scanning && s.run) {
            if (Connect(mem.addr, mem.type, false, mem.name)) failures = 0;
            else ++failures;
        }
        // Between tries: a short pause, longer once the pad seems away.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(failures > 5 ? 5000 : 500));
    }
    {
        std::lock_guard<std::mutex> lock(s.mu); // nobody notifies a deleted task
        s.task = nullptr;
    }
    s.task_done = true;
    vTaskDelete(nullptr);
}

void HostTask(void*) {
    nimble_port_run(); // returns after nimble_port_stop()
    nimble_port_freertos_deinit();
}

} // namespace

// ---- Gamepad ----------------------------------------------------------------

Gamepad& Gamepad::Get() {
    static Gamepad g;
    return g;
}

bool Gamepad::Start() {
    State& s = S();
    if (s.started) return true;
    if (!s.task_done) {
        ESP_LOGW(TAG, "previous stop did not finish");
        return false;
    }
    LoadRemembered();
    esp_err_t err = nimble_port_init(); // controller + host
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        return false;
    }
    if (!s.hidh_inited) {
        esp_hidh_config_t cfg = {};
        cfg.callback = OnHidEvent;
        cfg.event_stack_size = 4096;
        cfg.callback_arg = nullptr;
        err = esp_hidh_init(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_hidh_init: %s", esp_err_to_name(err));
            nimble_port_deinit();
            return false;
        }
        s.hidh_inited = true;
    }
    // Just Works with bonding (pads have no keyboard or display), keys
    // exchanged both ways so a pad using private addresses is found again.
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    nimble_port_freertos_init(HostTask);
    for (int i = 0; i < 100 && !ble_hs_synced(); ++i) vTaskDelay(pdMS_TO_TICKS(20));
    if (!ble_hs_synced()) ESP_LOGW(TAG, "host not synced yet");

    s.run = true;
    s.task_done = false;
    s.started = true;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.error.clear();
        s.pair_pending = false;
    }
    TaskHandle_t task = nullptr;
    if (xTaskCreate(ManagerTask, "gamepad", 4096, nullptr, tskIDLE_PRIORITY + 3, &task) != pdPASS) {
        ESP_LOGE(TAG, "no task");
        s.task_done = true;
        s.run = false;
        Stop();
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.task = task;
    }
    ESP_LOGI(TAG, "started");
    return true;
}

void Gamepad::Stop() {
    State& s = S();
    if (!s.started) return;
    s.run = false;
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    s.scanning = false;
    CancelConnect();
    {
        std::lock_guard<std::mutex> lock(s.mu);
        if (s.dev && esp_hidh_dev_exists(s.dev)) esp_hidh_dev_close(s.dev);
        if (s.task) xTaskNotifyGive(s.task);
    }
    // The manager may be inside esp_hidh_dev_open (discovery after a connect).
    for (int i = 0; i < 200 && !s.task_done; ++i) {
        CancelConnect();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.task = nullptr;
    }
    if (!s.task_done) {
        // Tearing the stack down under it would crash: leave the radio on.
        ESP_LOGE(TAG, "manager task stuck: Bluetooth left on");
        return;
    }
    for (int i = 0; i < 60 && s.connected; ++i) vTaskDelay(pdMS_TO_TICKS(50)); // the CLOSE event
    if (esp_hidh_deinit() == ESP_OK) s.hidh_inited = false;
    else ESP_LOGW(TAG, "esp_hidh_deinit failed (a device left open)");
    if (nimble_port_stop() == 0) {
        const esp_err_t err = nimble_port_deinit(); // host, then controller disable + deinit (radio off)
        if (err != ESP_OK) ESP_LOGE(TAG, "nimble_port_deinit: %s", esp_err_to_name(err));
    } else {
        ESP_LOGE(TAG, "nimble_port_stop failed");
    }
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.dev = nullptr;
        s.layout = Layout{};
        s.found.clear();
        ClearInput();
    }
    s.connected = false;
    s.battery = -1;
    s.started = false;
    ESP_LOGI(TAG, "stopped");
}

bool Gamepad::Started() const { return S().started; }

bool Gamepad::Connected() const { return S().connected; }

std::string Gamepad::Name() const {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.mem.valid && !s.mem.name.empty()) return s.mem.name;
    if (s.connected && !s.live_name.empty()) return s.live_name;
    if (s.mem.valid || s.connected) return "Tay cầm";
    return {};
}

uint8_t Gamepad::Buttons() const {
    const State& s = S();
    return s.connected ? s.buttons.load() : 0;
}

bool Gamepad::TakeMenuPress() { return S().menu_press.exchange(false); }

// ---- gamepad_pairing --------------------------------------------------------

namespace gamepad_pairing {

Phase GetPhase() {
    State& s = S();
    if (!s.started) return Phase::kOff;
    if (s.connected) return Phase::kConnected;
    if (s.scanning) return Phase::kScanning;
    if (s.connecting) return Phase::kConnecting;
    std::lock_guard<std::mutex> lock(s.mu);
    return s.pair_pending || s.mem.valid ? Phase::kConnecting : Phase::kIdle;
}

bool StartScan(int seconds) {
    State& s = S();
    if (!s.started) return false;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.found.clear();
        s.error.clear();
    }
    s.scanning = true; // the manager does not start a new reconnect meanwhile
    ble_gap_disc_params params = {};
    params.itvl = 0x50;  // 50 ms
    params.window = 0x30; // 30 ms
    params.passive = 0;   // active: scan responses carry the names
    params.filter_duplicates = 0;
    int rc = BLE_HS_EBUSY;
    for (int i = 0; i < 40; ++i) {
        CancelConnect(); // a reconnect in progress holds the radio
        rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, seconds * 1000, &params, OnDisc, nullptr);
        if (rc == 0 || (rc != BLE_HS_EBUSY && rc != BLE_HS_EALREADY)) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_disc: %d", rc);
        s.scanning = false;
        return false;
    }
    return true;
}

void StopScan() {
    State& s = S();
    if (!s.started) return;
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    s.scanning = false;
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.task) xTaskNotifyGive(s.task);
}

std::vector<Found> Results() {
    State& s = S();
    std::vector<Found> out;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        out = s.found;
    }
    std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) {
        if (a.hid != b.hid) return a.hid;
        return a.rssi > b.rssi;
    });
    return out;
}

void Pair(const Found& f) {
    State& s = S();
    if (!s.started) return;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.error.clear();
        s.pair_target = f;
        s.pair_pending = true; // the manager disconnects the pad now, then connects this one
    }
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    s.scanning = false;
    CancelConnect(); // a reconnect of the remembered pad in progress
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.task) xTaskNotifyGive(s.task);
}

std::string LastError() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.error;
}

bool Remembered() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.mem.valid;
}

std::string RememberedAddress() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.mem.valid ? AddrText(s.mem.addr) : std::string();
}

void Forget() {
    State& s = S();
    {
        std::lock_guard<std::mutex> lock(s.mu);
        s.mem = SavedPad{};
        s.pair_pending = false;
        if (s.started && s.dev && esp_hidh_dev_exists(s.dev)) esp_hidh_dev_close(s.dev);
    }
    StoreRemembered(SavedPad{});
    if (!s.started) return;
    CancelConnect();
    for (int i = 0; i < 40 && s.connected; ++i) vTaskDelay(pdMS_TO_TICKS(50));
    ble_store_clear(); // only gamepads are bonded here
    ESP_LOGI(TAG, "forgotten");
}

int Battery() { return S().battery; }

std::string LastReport() {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.report_len == 0) return {};
    std::string out = "#" + std::to_string(s.report_id) + ":";
    char hex[4];
    for (size_t i = 0; i < s.report_len; ++i) {
        snprintf(hex, sizeof(hex), " %02X", s.report[i]);
        out += hex;
    }
    return out;
}

uint32_t RawButtons() { return S().connected ? S().raw.load() : 0; }

bool HomeHeld() { return S().connected && S().home; }

std::string AddrText(const uint8_t addr[6]) {
    char buf[20];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
    return buf;
}

} // namespace gamepad_pairing
