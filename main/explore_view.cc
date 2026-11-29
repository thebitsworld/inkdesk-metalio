#include "explore_view.h"

#include <algorithm>
#include <nvs.h>

using namespace ui;

namespace {

constexpr const char* kNamespace = "explore";
constexpr const char* kGridKey = "grid";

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

void ExploreView::Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note) {
    struct Row {
        Item item;
        Icon icon;
        const char* title;
        const char* short_title; // under its icon in the grid
        std::string note;
    };
    const Row rows[] = {
        {Item::kFiles, Icon::kFolder, "Quản lý tệp", "Quản lý tệp", "Thư mục và tệp trên thẻ nhớ"},
        {Item::kSend, Icon::kSend, "Truyền tệp qua Wi-Fi", "Truyền Wi-Fi", "Quản lý tệp từ điện thoại, máy tính"},
        {Item::kUsb, Icon::kUsb, "Truyền tệp qua USB", "Truyền USB", "Thẻ nhớ thành ổ đĩa trên máy tính"},
        {Item::kOpds, Icon::kGlobe, "Thư viện mạng", "Sách mạng", "Gutenberg và thư viện OPDS bạn thêm"},
        {Item::kSync, Icon::kSync, "Đồng bộ KOReader", "KOReader", sync_note},
        {Item::kStats, Icon::kStats, "Thống kê đọc", "Thống kê", stats_note},
        {Item::kDesk, Icon::kCalendar, "Desk", "Desk", "Đồng hồ, lịch âm, thời tiết, máy tính"},
        {Item::kPokemon, Icon::kApps, "Pokémon", "Pokémon", pokemon_note},
        {Item::kGameBoy, Icon::kPlay, "Game Boy", "Game Boy", "Trò chơi Game Boy, Game Boy Color của bạn"},
        {Item::kAssistant, Icon::kMic, "Trợ lý AI", "Trợ lý AI", "Hỏi bằng giọng nói: giữ để nói, thả để gửi"},
        {Item::kRecorder, Icon::kMic, "Ghi âm", "Ghi âm", "Thử mic và loa: giữ để ghi, thả để nghe"},
        {Item::kApps, Icon::kChip, "Ứng dụng", "Ứng dụng", "Trò chơi và tiện ích Lua trên thẻ nhớ"},
    };
    const int count = static_cast<int>(sizeof(rows) / sizeof(rows[0]));
    const bool grid = Grid();
    metalio_panel_clear();
    StatusBar();
    int y = Header("Thêm", false) + 8;
    DrawSwitch(grid);
    rows_.clear();
    rows_.push_back({SwitchButton(), Item::kSwitchView});
    if (grid) {
        // 3 a row: a big icon in a rounded tile, its name under it.
        constexpr int kCols = 3;
        const int rows_n = (count + kCols - 1) / kCols;
        const int cell_w = (kW - 2 * kPad) / kCols;
        const int cell_h = std::min(230, (kTabBarY - 8 - y) / rows_n);
        for (int i = 0; i < count; ++i) {
            const Row& r = rows[i];
            const Rect cell{kPad + (i % kCols) * cell_w, y + (i / kCols) * cell_h, cell_w, cell_h};
            const int tile = std::min(120, cell_h - 70);
            const Rect t{cell.CenterX() - tile / 2, cell.y + 12, tile, tile};
            RoundFrame(t, 22, 2, kRule);
            DrawIcon(r.icon, t.CenterX() - 32, t.CenterY() - 32, 64);
            TextCenter(UiSize::kBody, r.short_title, cell.CenterX(), t.Bottom() + 40, kBlack, kWhite, cell_w - 12);
            rows_.push_back({cell, r.item});
        }
    } else {
        // 118 px a row while they fit above the tab bar, else shared out.
        const int row_h = std::min(118, (kTabBarY - 4 - y) / count);
        for (const Row& r : rows) {
            const Rect box{kPad, y, kW - 2 * kPad, row_h};
            DrawIcon(r.icon, box.x + 4, box.CenterY() - 24, 48);
            const int x = box.x + 80, w = box.Right() - 40 - x;
            Text(UiSize::kLargeBold, r.title, x, box.y + row_h * 56 / 118, kBlack, kWhite, w);
            if (!r.note.empty()) Text(UiSize::kSmall, r.note, x, box.y + row_h * 96 / 118, kInk2, kWhite, w);
            DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 15, 30, kInk2);
            HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
            rows_.push_back({box, r.item});
            y += row_h;
        }
    }
    TabBar(Tab::kExplore);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

ExploreView::Item ExploreView::Hit(int x, int y) const {
    for (const auto& [r, item] : rows_) {
        if (r.Hit(x, y)) return item;
    }
    return Item::kNone;
}
