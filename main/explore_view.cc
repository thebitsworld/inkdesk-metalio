#include "explore_view.h"

#include <algorithm>
#include <nvs.h>

using namespace ui;

namespace {

constexpr const char* kNamespace = "explore";
constexpr const char* kGridKey = "grid";
constexpr const char* kOrderKey = "order";   // one letter an app: 'a' + its Item number
constexpr const char* kHiddenKey = "hidden"; // a bit an Item number

using Item = ExploreView::Item;

// The switch at the top right: it shows the view a tap goes to.
Rect SwitchButton() { return {kW - kPad - 64, kStatusH + 14, 64, 64}; }

void DrawSwitch(bool to_list) {
    const Rect b = SwitchButton();
    RoundFrame(b, 12, 2, kBlack);
    const float x = static_cast<float>(b.x + 14), y = static_cast<float>(b.y + 14);
    Shape s(x, y, 36, 24, 2.5f);
    if (to_list) { // three lines with a dot before each
        for (float ly : {6.f, 12.f, 18.f}) {
            s.Dot(4, ly, 1.6f);
            s.Line(9, ly, 21, ly);
        }
    } else { // four squares
        s.Poly({3, 3, 10, 3, 10, 10, 3, 10}, true);
        s.Poly({14, 3, 21, 3, 21, 10, 14, 10}, true);
        s.Poly({3, 14, 10, 14, 10, 21, 3, 21}, true);
        s.Poly({14, 14, 21, 14, 21, 21, 14, 21}, true);
    }
    s.Draw();
}

// A rounded button with a word in it.
Rect Button(int x, int y, int w, int h, const char* text, bool dark, bool enabled = true) {
    const Rect b{x, y, w, h};
    if (dark) RoundFill(b, 14, kBlack);
    else RoundFrame(b, 14, 2, enabled ? kBlack : kRule);
    TextMiddle(UiSize::kBody, text, b, true, dark ? kWhite : (enabled ? kBlack : kInk2), dark ? kBlack : kWhite);
    return b;
}

} // namespace

struct ExploreView::Entry {
    Item item;
    Icon icon;
    const char* title;
    const char* short_title; // under its icon in the grid
    const char* note;        // nullptr: notes_[note_index]
    int note_index;
};

namespace {
// The default order.
const ExploreView::Entry kEntries[] = {
    {Item::kFiles, Icon::kFolder, "Quản lý tệp", "Quản lý tệp", "Thư mục và tệp trên thẻ nhớ", 0},
    {Item::kSend, Icon::kSend, "Truyền tệp qua Wi-Fi", "Truyền Wi-Fi", "Quản lý tệp từ điện thoại, máy tính", 0},
    {Item::kUsb, Icon::kUsb, "Truyền tệp qua USB", "Truyền USB", "Thẻ nhớ thành ổ đĩa trên máy tính", 0},
    {Item::kOpds, Icon::kGlobe, "Thư viện mạng", "Sách mạng", "Gutenberg và thư viện OPDS bạn thêm", 0},
    {Item::kSync, Icon::kSync, "Đồng bộ KOReader", "KOReader", nullptr, 0},
    {Item::kStats, Icon::kStats, "Thống kê đọc", "Thống kê", nullptr, 1},
    {Item::kDesk, Icon::kCalendar, "Desk", "Desk", "Đồng hồ, lịch âm, thời tiết, máy tính", 0},
    {Item::kPokemon, Icon::kApps, "Pokémon", "Pokémon", nullptr, 2},
    {Item::kGameBoy, Icon::kPlay, "Game Boy", "Game Boy", "Trò chơi Game Boy, Game Boy Color của bạn", 0},
    {Item::kAssistant, Icon::kMic, "Trợ lý AI", "Trợ lý AI", "Hỏi bằng giọng nói: giữ để nói, thả để gửi", 0},
    {Item::kRecorder, Icon::kVolume, "Ghi âm", "Ghi âm", "Thử mic và loa: giữ để ghi, thả để nghe", 0},
    {Item::kApps, Icon::kChip, "Ứng dụng", "Ứng dụng", "Trò chơi và tiện ích Lua trên thẻ nhớ", 0},
};
const ExploreView::Entry& EntryOf(Item it) {
    for (const auto& e : kEntries) {
        if (e.item == it) return e;
    }
    return kEntries[0];
}

bool Known(int n) {
    for (const auto& e : kEntries) {
        if (static_cast<int>(e.item) == n) return true;
    }
    return false;
}
} // namespace

bool ExploreView::Grid() const {
    if (grid_ < 0) {
        grid_ = 1; // the grid unless the list was chosen
        nvs_handle_t h;
        if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
            uint8_t v = 1;
            if (nvs_get_u8(h, kGridKey, &v) == ESP_OK) grid_ = v ? 1 : 0;
            nvs_close(h);
        }
    }
    return grid_ != 0;
}

void ExploreView::SwitchView() {
    grid_ = Grid() ? 0 : 1;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, kGridKey, static_cast<uint8_t>(grid_));
    nvs_commit(h);
    nvs_close(h);
}

void ExploreView::Load() const {
    if (loaded_) return;
    loaded_ = true;
    order_.clear();
    hidden_ = 0;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        char buf[64] = {};
        size_t len = sizeof(buf);
        if (nvs_get_str(h, kOrderKey, buf, &len) == ESP_OK) {
            for (const char* c = buf; *c; ++c) {
                const int n = *c - 'a';
                const Item it = static_cast<Item>(n);
                if (Known(n) && std::find(order_.begin(), order_.end(), it) == order_.end()) order_.push_back(it);
            }
        }
        uint32_t v = 0;
        if (nvs_get_u32(h, kHiddenKey, &v) == ESP_OK) hidden_ = v;
        nvs_close(h);
    }
    for (const auto& e : kEntries) { // new apps (and a first start): at the end
        if (std::find(order_.begin(), order_.end(), e.item) == order_.end()) order_.push_back(e.item);
    }
}

void ExploreView::Save() const {
    std::string s;
    for (Item it : order_) s += static_cast<char>('a' + static_cast<int>(it));
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, kOrderKey, s.c_str());
    nvs_set_u32(h, kHiddenKey, hidden_);
    nvs_commit(h);
    nvs_close(h);
}

bool ExploreView::Hidden(Item it) const {
    return (hidden_ >> static_cast<int>(it)) & 1u;
}

void ExploreView::Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note) {
    notes_[0] = sync_note;
    notes_[1] = stats_note;
    notes_[2] = pokemon_note;
    arranging_ = false;
    picked_ = Item::kNone;
    Draw(true);
}

void ExploreView::StartArrange(Item picked) {
    Load();
    arranging_ = true;
    picked_ = picked;
    Draw(true);
}

ExploreView::Arrange ExploreView::ArrangeTouch(int x, int y) {
    if (done_.Hit(x, y, 8)) {
        arranging_ = false;
        picked_ = Item::kNone;
        return Arrange::kDone;
    }
    if (reset_.Hit(x, y, 8)) {
        order_.clear();
        for (const auto& e : kEntries) order_.push_back(e.item);
        hidden_ = 0;
        picked_ = Item::kNone;
        Save();
        Draw(false);
        return Arrange::kNone;
    }
    if (hide_.Hit(x, y, 8)) {
        if (picked_ == Item::kNone) return Arrange::kNone;
        const uint32_t bit = 1u << static_cast<int>(picked_);
        if (!(hidden_ & bit)) { // the last one shown stays: the tab is never empty
            int shown = 0;
            for (Item it : order_) shown += Hidden(it) ? 0 : 1;
            if (shown <= 1) return Arrange::kNone;
        }
        hidden_ ^= bit;
        picked_ = Item::kNone;
        Save();
        Draw(false);
        return Arrange::kNone;
    }
    Item hit = Item::kNone;
    for (const auto& [r, it] : rows_) {
        if (r.Hit(x, y) && it != Item::kSwitchView) hit = it;
    }
    if (hit == Item::kNone) return Arrange::kNone;
    if (picked_ == Item::kNone) {
        picked_ = hit;
    } else if (hit == picked_) {
        picked_ = Item::kNone;
    } else { // the picked one to where the tap was; the ones between shift
        const auto from = std::find(order_.begin(), order_.end(), picked_);
        const auto to = std::find(order_.begin(), order_.end(), hit);
        if (from < to) std::rotate(from, from + 1, to + 1);
        else std::rotate(to, from, from + 1);
        picked_ = Item::kNone;
        Save();
    }
    Draw(false);
    return Arrange::kNone;
}

void ExploreView::Draw(bool full) {
    Load();
    const bool grid = arranging_ || Grid(); // arranging is always on the grid
    std::vector<Item> shown;
    for (Item it : order_) {
        if (arranging_ || !Hidden(it)) shown.push_back(it);
    }
    metalio_panel_clear();
    StatusBar();
    int y = Header(arranging_ ? "Sắp xếp" : "Thêm", false) + 8;
    rows_.clear();
    done_ = hide_ = reset_ = Rect{};
    int bottom = kTabBarY - 8;
    if (arranging_) {
        done_ = Button(kW - kPad - 120, kStatusH + 14, 120, 64, "Xong", true);
        // The hint and the two buttons above the tab bar.
        constexpr int kBarH = 150;
        bottom = kTabBarY - kBarH;
        const char* hint = picked_ == Item::kNone ? "Chạm một mục để chọn" : "Chạm chỗ muốn đặt, hoặc chạm lại để bỏ chọn";
        TextCenter(UiSize::kSmall, hint, kW / 2, bottom + 34, kInk2);
        const int bw = (kW - 2 * kPad - 20) / 2, by = bottom + 58;
        const bool picked_hidden = picked_ != Item::kNone && Hidden(picked_);
        hide_ = Button(kPad, by, bw, 72, picked_hidden ? "Hiện mục này" : "Ẩn mục này", false, picked_ != Item::kNone);
        reset_ = Button(kPad + bw + 20, by, bw, 72, "Mặc định", false);
    } else {
        DrawSwitch(grid);
        rows_.push_back({SwitchButton(), Item::kSwitchView});
    }
    const int count = static_cast<int>(shown.size());
    if (grid) {
        // 3 a row: a big icon in a rounded tile, its name under it.
        constexpr int kCols = 3;
        const int rows_n = std::max(4, (count + kCols - 1) / kCols);
        const int cell_w = (kW - 2 * kPad) / kCols;
        const int cell_h = std::min(230, (bottom - y) / rows_n);
        for (int i = 0; i < count; ++i) {
            const Entry& e = EntryOf(shown[i]);
            const bool hidden = Hidden(e.item), picked = e.item == picked_;
            const Rect cell{kPad + (i % kCols) * cell_w, y + (i / kCols) * cell_h, cell_w, cell_h};
            const int tile = std::min(120, cell_h - 70);
            const Rect t{cell.CenterX() - tile / 2, cell.y + 12, tile, tile};
            const uint8_t ink = hidden && !picked ? kInk2 : kBlack;
            if (picked) RoundFill(t, 22, kBlack);
            else RoundFrame(t, 22, 2, hidden ? kRule : (arranging_ ? kInk2 : kRule));
            DrawIcon(e.icon, t.CenterX() - 32, t.CenterY() - 32, 64, picked ? kWhite : ink, picked ? kBlack : kWhite);
            const std::string label = hidden ? std::string("(ẩn) ") + e.short_title : e.short_title;
            TextCenter(picked ? UiSize::kSmallBold : UiSize::kBody, label, cell.CenterX(), t.Bottom() + 40, ink, kWhite,
                       cell_w - 12);
            rows_.push_back({cell, e.item});
        }
    } else {
        // 118 px a row while they fit above the tab bar, else shared out.
        const int row_h = std::min(118, (kTabBarY - 4 - y) / std::max(1, count));
        for (Item it : shown) {
            const Entry& e = EntryOf(it);
            const std::string note = e.note ? e.note : notes_[e.note_index];
            const Rect box{kPad, y, kW - 2 * kPad, row_h};
            DrawIcon(e.icon, box.x + 4, box.CenterY() - 24, 48);
            const int x = box.x + 80, w = box.Right() - 40 - x;
            Text(UiSize::kLargeBold, e.title, x, box.y + row_h * 56 / 118, kBlack, kWhite, w);
            if (!note.empty()) Text(UiSize::kSmall, note, x, box.y + row_h * 96 / 118, kInk2, kWhite, w);
            DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 15, 30, kInk2);
            HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
            rows_.push_back({box, e.item});
            y += row_h;
        }
    }
    TabBar(Tab::kExplore);
    // Arranging, each tap: grays without the black flash.
    metalio_panel_refresh(full ? METALIO_REFRESH_FULL : METALIO_REFRESH_GRAY);
}

ExploreView::Item ExploreView::Hit(int x, int y) const {
    for (const auto& [r, item] : rows_) {
        if (r.Hit(x, y)) return item;
    }
    return Item::kNone;
}
