#include "explore_view.h"

using namespace ui;

void ExploreView::Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note) {
    struct Row {
        Item item;
        Icon icon;
        const char* title;
        std::string note;
    };
    const Row rows[] = {
        {Item::kFiles, Icon::kFolder, "Quản lý tệp", "Thư mục và tệp trên thẻ nhớ"},
        {Item::kSend, Icon::kSend, "Truyền tệp qua Wi-Fi", "Quản lý tệp từ điện thoại, máy tính"},
        {Item::kUsb, Icon::kUsb, "Truyền tệp qua USB", "Thẻ nhớ thành ổ đĩa trên máy tính"},
        {Item::kOpds, Icon::kGlobe, "Thư viện mạng", "Gutenberg và thư viện OPDS bạn thêm"},
        {Item::kSync, Icon::kSync, "Đồng bộ KOReader", sync_note},
        {Item::kStats, Icon::kStats, "Thống kê đọc", stats_note},
        {Item::kDesk, Icon::kCalendar, "Desk", "Đồng hồ, lịch âm, thời tiết, máy tính"},
        {Item::kPokemon, Icon::kApps, "Pokémon", pokemon_note},
        {Item::kApps, Icon::kChip, "Ứng dụng", "Trò chơi và tiện ích Lua trên thẻ nhớ"},
    };
    metalio_panel_clear();
    StatusBar();
    int y = Header("Thêm", false) + 8;
    rows_.clear();
    constexpr int kRowH = 106; // nine rows above the tab bar
    for (const Row& r : rows) {
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        DrawIcon(r.icon, box.x + 4, box.CenterY() - 24, 48);
        const int x = box.x + 80, w = box.Right() - 40 - x;
        Text(UiSize::kLargeBold, r.title, x, box.y + 50, kBlack, kWhite, w);
        if (!r.note.empty()) Text(UiSize::kSmall, r.note, x, box.y + 87, kInk2, kWhite, w);
        DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 15, 30, kInk2);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, r.item});
        y += kRowH;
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
