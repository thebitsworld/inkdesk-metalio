#include "settings_view.h"

#include "fonts.h"
#include "sd_fonts.h"

#include <algorithm>
#include <cstdio>
#include <memory>

using namespace ui;

namespace {

constexpr int kTop = kStatusH + kHeaderH + 8;
constexpr int kBottom = kTabBarY - 60; // the page footer above the tab bar
constexpr int kSectionH = 64;
constexpr int kEntryH = 92;
constexpr int kFontRowH = 104;

// The first level: groups 0-5, then screens of their own.
struct Entry {
    const char* section; // starts a section, or nullptr
    const char* label;
    int group;           // -1: a screen
    SettingsView::Event screen;
};
const Entry kEntries[] = {
    {"ĐỌC SÁCH", "Trang sách", 0, SettingsView::Event::kNone},
    {nullptr, "Chân trang", 1, SettingsView::Event::kNone},
    {nullptr, "Đọc và phím", 2, SettingsView::Event::kNone},
    {"MÀN HÌNH VÀ ĐÈN", "Màn hình", 3, SettingsView::Event::kNone},
    {nullptr, "Đèn nền", 4, SettingsView::Event::kNone},
    {nullptr, "Nghỉ và tắt máy", 5, SettingsView::Event::kNone},
    {"KẾT NỐI VÀ HỆ THỐNG", "Wi-Fi", -1, SettingsView::Event::kWifi},
    {nullptr, "Đồng bộ KOReader", -1, SettingsView::Event::kSync},
    {nullptr, "Thư viện mạng", -1, SettingsView::Event::kOpds},
    {nullptr, "Ngày giờ", -1, SettingsView::Event::kClock},
    {nullptr, "Desk", 6, SettingsView::Event::kNone},
};
constexpr int kEntryCount = sizeof(kEntries) / sizeof(kEntries[0]);

// Preview of a built-in reading family (its name in its own letters).
TextPage& Preview(int family) {
    static std::unique_ptr<TextPage> pages[2];
    if (!pages[family]) pages[family] = std::make_unique<TextPage>(ReaderFonts(family, 16).regular);
    return *pages[family];
}

} // namespace

const std::vector<SettingsView::Group>& SettingsView::Groups() {
    static const std::vector<Group> groups = {
        {"Trang sách",
         {
             {Setting::kFontFamily, Ctl::kFonts, "có sẵn hoặc phông trên thẻ nhớ", {}},
             {Setting::kFontSize, Ctl::kStepper, nullptr, {}, 0, " pt"},
             {Setting::kLineSpacing, Ctl::kStepper, nullptr, {}, 0, ""},
             {Setting::kMargin, Ctl::kStepper, "hai bên trang", {}, 0, " px"},
             {Setting::kAlign, Ctl::kSegment, nullptr, {"Đều hai bên", "Trái"}},
             {Setting::kIndent, Ctl::kToggle, "đầu mỗi đoạn", {}, 0},
             {Setting::kParagraphGap, Ctl::kSegment, nullptr, {}},
             {Setting::kWordSpacing, Ctl::kSegment, nullptr, {}},
             {Setting::kLetterSpacing, Ctl::kSegment, nullptr, {"Sát", "Vừa", "Thưa", "Rất thưa"}},
         }},
        {"Chân trang",
         {
             {Setting::kFooterLeft, Ctl::kSheet, "góc dưới bên trái trang", {}},
             {Setting::kFooterRight, Ctl::kSheet, "góc dưới bên phải trang", {}},
             {Setting::kFooterBar, Ctl::kSegment, "vạch tiến độ dưới trang", {}},
         }},
        {"Đọc và phím",
         {
             {Setting::kKeyDirection, Ctl::kSegment, "phím nào lật sang trang sau", {"Xuống: trang sau", "Lên: trang sau"}},
             {Setting::kKeyHold, Ctl::kToggle, "giữ phím âm lượng để sang chương", {}, 0},
             {Setting::kDailyGoal, Ctl::kStepper, "phút đọc mỗi ngày", {}, 0, ""},
             {Setting::kLibraryView, Ctl::kSegment, "thư viện hiện", {}},
         }},
        {"Màn hình",
         {
             {Setting::kBlackDepth, Ctl::kSegment, "độ đậm của màn (VCOM)", {"Vừa", "Đậm", "Rất đậm"}},
             {Setting::kCleanEvery, Ctl::kSegment, "chớp sạch bóng mờ sau mỗi", {"4 trang", "8 trang", "16 trang", "Không"}},
             {Setting::kSleepScreen, Ctl::kSegment, "khi máy nghỉ hiện", {"Bìa sách", "Trang đang đọc"}},
         }},
        {"Đèn nền",
         {
             {Setting::kLightColor, Ctl::kSegment, "màu khi bật đèn", {"Ấm (vàng)", "Lạnh (trắng)", "Cả hai"}},
             {Setting::kLightLevel, Ctl::kStepper, "khi bật đèn", {}, 0, ""},
             {Setting::kLightOnAt, Ctl::kSheet, "cần đặt giờ trước", {}},
             {Setting::kLightOffAt, Ctl::kSheet, nullptr, {}},
         }},
        {"Nghỉ và tắt máy",
         {
             {Setting::kStandbyAfter, Ctl::kSegment, "không chạm, không bấm phím", {}},
             {Setting::kPowerOffAfter, Ctl::kSegment, "nghỉ lâu hơn thì tắt hẳn", {}},
         }},
        {"Desk",
         {
             {Setting::kCount, Ctl::kAction, "đồng hồ, lịch âm, thời tiết, máy tính", {}, 0, "", "Mở Desk ngay", Event::kDeskOpen},
             {Setting::kDeskWhen, Ctl::kSegment, nullptr, {}},
             {Setting::kDeskOrient, Ctl::kSegment, "theo cảm biến nghiêng", {}},
             {Setting::kDeskWeather, Ctl::kSegment, "khi cắm sạc: 10 phút", {}},
             {Setting::kDeskQuiet, Ctl::kSegment, "chỉ đổi giờ, không bật Wi-Fi", {}},
             {Setting::kCount, Ctl::kAction, "Open-Meteo · trống: đoán theo mạng", {}, 0, "", "Vị trí thời tiết", Event::kDeskCity},
             {Setting::kCount, Ctl::kAction, "desk_agent.py trên máy tính, cổng 8765", {}, 0, "", "Máy tính", Event::kDeskAgent},
         }},
    };
    return groups;
}

std::string SettingsView::Summary(int group) const {
    const Settings& cfg = Settings::Get();
    auto v = [&](Setting s) { return std::string(cfg.ValueText(s)); };
    switch (group) {
    case 0: {
        const std::string family = cfg.FontName().empty() ? v(Setting::kFontFamily) : cfg.FontName();
        return family + " " + v(Setting::kFontSize) + " · lề " + v(Setting::kMargin);
    }
    case 1: return v(Setting::kFooterLeft) + " · " + v(Setting::kFooterRight);
    case 2: return cfg.Index(Setting::kDailyGoal) == 0 ? v(Setting::kKeyDirection) : "Mục tiêu " + v(Setting::kDailyGoal);
    case 3: return "Làm sạch: " + v(Setting::kCleanEvery);
    case 4: return v(Setting::kLightColor) + " · " + v(Setting::kLightLevel);
    case 5: return "Nghỉ sau " + v(Setting::kStandbyAfter);
    case 6: return "Khi nghỉ: " + v(Setting::kDeskWhen);
    }
    return {};
}

int SettingsView::ItemHeight(const Item& it) const {
    switch (it.ctl) {
    case Ctl::kSegment: return 150;
    case Ctl::kStepper:
    case Ctl::kToggle: return 104;
    case Ctl::kSheet:
    case Ctl::kFonts:
    case Ctl::kAction: return 100;
    }
    return 100;
}

void SettingsView::ShowTop() {
    level_ = Level::kTop;
    page_ = 0;
    Show();
}

void SettingsView::Show() {
    metalio_panel_clear();
    StatusBar();
    switch (level_) {
    case Level::kTop:
        DrawTop();
        break;
    case Level::kGroup:
    case Level::kSheet:
        DrawGroup();
        break;
    case Level::kFonts:
        DrawFonts();
        break;
    }
    TabBar(Tab::kSettings);
    if (level_ == Level::kSheet) OpenSheet(sheet_item_);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void SettingsView::DrawTop() {
    Header("Cài đặt", false, "", false);
    // Pages: entries in order, a section heading with its first row.
    std::vector<int> page_of(kEntryCount);
    int page = 0, y = kTop;
    for (int i = 0; i < kEntryCount; ++i) {
        const int h = kEntryH + (kEntries[i].section ? kSectionH : 0);
        if (y + h > kBottom) {
            ++page;
            y = kTop;
        }
        page_of[i] = page;
        y += h;
    }
    pages_ = page + 1;
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    y = kTop;
    for (int i = 0; i < kEntryCount; ++i) {
        if (page_of[i] != page_) continue;
        const Entry& e = kEntries[i];
        if (e.section) y = Section(e.section, y + 16) + 4;
        std::string value;
        if (e.group >= 0) {
            value = Summary(e.group);
        } else {
            switch (e.screen) {
            case Event::kWifi: value = status_.wifi; break;
            case Event::kSync: value = status_.sync; break;
            case Event::kOpds: value = status_.opds; break;
            case Event::kClock: value = status_.clock; break;
            default: break;
            }
        }
        // The value gets what the label leaves.
        const int room = kW - 2 * kPad - Width(UiSize::kBody, e.label) - 60;
        value = EllipsizeLine(Face(UiSize::kSmall), value, room);
        const Rect r = ValueRow(y, kEntryH, e.label, "", value);
        rows_.push_back({r, r, i});
        y += kEntryH;
    }
    PageFooter(page_, pages_, true);
}

void SettingsView::DrawItem(const Item& it, int y, Row* row) {
    const Settings& cfg = Settings::Get();
    const int h = ItemHeight(it);
    const Rect box{kPad, y, kW - 2 * kPad, h};
    row->box = box;
    if (it.ctl == Ctl::kAction) {
        std::string value;
        if (it.event == Event::kDeskCity) value = status_.desk_city;
        if (it.event == Event::kDeskAgent) value = status_.desk_agent;
        value = EllipsizeLine(Face(UiSize::kSmall), value, 260);
        ValueRow(y, h, it.label, it.note ? it.note : "", value);
        row->control = box;
        return;
    }
    const std::string label = cfg.Label(it.s);
    const bool fixed_depth = it.s == Setting::kBlackDepth && calibrated_vcom_ > 0;
    std::string note = it.note ? it.note : "";
    if (fixed_depth) note = "máy có VCOM riêng: " + std::to_string(calibrated_vcom_) + " mV";
    switch (it.ctl) {
    case Ctl::kSegment: {
        Text(UiSize::kBody, label, box.x, y + 40);
        if (!note.empty()) TextRight(UiSize::kCaption, note, box.Right(), y + 40, kInk2);
        std::vector<std::string> labels;
        for (int i = 0; i < cfg.Choices(it.s); ++i) {
            labels.push_back(i < static_cast<int>(it.labels.size()) ? it.labels[i] : cfg.ChoiceText(it.s, i));
        }
        row->control = {box.x, y + 62, box.w, 64};
        Segmented(row->control, labels, fixed_depth ? -1 : cfg.Index(it.s));
        break;
    }
    case Ctl::kStepper: {
        constexpr int kStepW = 300, kStepH = 64;
        row->control = {box.Right() - kStepW, box.CenterY() - kStepH / 2, kStepW, kStepH};
        const int text_w = row->control.x - box.x - 16;
        if (note.empty()) {
            TextMiddle(UiSize::kBody, label, {box.x, y, text_w, h}, false);
        } else {
            Text(UiSize::kBody, label, box.x, box.CenterY() - 4, kBlack, kWhite, text_w);
            Text(UiSize::kCaption, note, box.x, box.CenterY() + 30, kInk2, kWhite, text_w);
        }
        Stepper(row->control, std::string(cfg.ValueText(it.s)) + it.unit);
        break;
    }
    case Ctl::kToggle: {
        const int tw = 76;
        const int text_w = box.w - tw - 20;
        if (note.empty()) {
            TextMiddle(UiSize::kBody, label, {box.x, y, text_w, h}, false);
        } else {
            Text(UiSize::kBody, label, box.x, box.CenterY() - 4, kBlack, kWhite, text_w);
            Text(UiSize::kCaption, note, box.x, box.CenterY() + 30, kInk2, kWhite, text_w);
        }
        row->control = Toggle(box.Right() - tw, box.CenterY() - 20, cfg.Index(it.s) == it.on_index);
        break;
    }
    case Ctl::kAction:
        return;
    case Ctl::kSheet:
    case Ctl::kFonts: {
        std::string value = cfg.ValueText(it.s);
        if (it.ctl == Ctl::kFonts && !cfg.FontName().empty()) value = cfg.FontName();
        ValueRow(y, h, label, note, value);
        row->control = box;
        return; // ValueRow draws its own rule
    }
    }
    HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
}

void SettingsView::DrawGroup() {
    const Group& g = Groups()[group_];
    Header(g.title, true);
    std::vector<int> page_of(g.items.size());
    int page = 0, y = kTop;
    for (size_t i = 0; i < g.items.size(); ++i) {
        const int h = ItemHeight(g.items[i]);
        if (y + h > kBottom) {
            ++page;
            y = kTop;
        }
        page_of[i] = page;
        y += h;
    }
    pages_ = page + 1;
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    y = kTop;
    for (size_t i = 0; i < g.items.size(); ++i) {
        if (page_of[i] != page_) continue;
        Row row;
        row.item = static_cast<int>(i);
        DrawItem(g.items[i], y, &row);
        rows_.push_back(row);
        y += ItemHeight(g.items[i]);
    }
    PageFooter(page_, pages_, true);
}

void SettingsView::OpenSheet(int item) {
    const Item& it = Groups()[group_].items[item];
    const Settings& cfg = Settings::Get();
    std::vector<Sheet::Row> rows;
    for (int i = 0; i < cfg.Choices(it.s); ++i) rows.push_back({cfg.ChoiceText(it.s, i), ""});
    sheet_.Draw(cfg.Label(it.s), "Chạm để chọn · chạm phía trên để huỷ", rows, cfg.Index(it.s), true);
}

std::vector<std::string> SettingsView::FontChoices() const {
    std::vector<std::string> out = {"", ""}; // Bitter, Lexend (built in)
    for (const std::string& f : SdFonts::Get().Families()) out.push_back(f);
    return out;
}

int SettingsView::FontChosen() const {
    const Settings& cfg = Settings::Get();
    if (cfg.FontName().empty()) return cfg.Index(Setting::kFontFamily);
    const std::vector<std::string>& card = SdFonts::Get().Families();
    const auto at = std::find(card.begin(), card.end(), cfg.FontName());
    return at == card.end() ? cfg.Index(Setting::kFontFamily) : 2 + static_cast<int>(at - card.begin());
}

void SettingsView::DrawFonts() {
    const std::vector<std::string> choices = FontChoices();
    char note[32];
    snprintf(note, sizeof(note), "%d phông", static_cast<int>(choices.size()));
    Header("Kiểu chữ", true, note);
    const int per_page = (kBottom - kTop - 60) / kFontRowH;
    pages_ = std::max(1, (static_cast<int>(choices.size()) + per_page - 1) / per_page);
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    const int chosen = FontChosen();
    int y = kTop;
    for (int i = page_ * per_page; i < static_cast<int>(choices.size()) && i < (page_ + 1) * per_page; ++i) {
        const Rect box{kPad, y, kW - 2 * kPad, kFontRowH};
        Ring(box.x + 18, box.CenterY(), 17, 3, kBlack);
        if (i == chosen) Disc(box.x + 18, box.CenterY(), 9, kBlack);
        const int x = box.x + 56;
        if (i < 2) {
            const char* name = Settings::Get().ChoiceText(Setting::kFontFamily, i);
            Preview(i).DrawLine((std::string(name) + " · Thói quen nguyên tử").c_str(), x, box.CenterY() + 2);
            Text(UiSize::kCaption, "có sẵn trong máy", x, box.CenterY() + 36, kInk2);
        } else {
            Text(i == chosen ? UiSize::kBodyBold : UiSize::kBody, choices[i], x, box.CenterY() + 4, kBlack, kWhite, box.Right() - x);
            Text(UiSize::kCaption, "thẻ nhớ · dựng cỡ chữ khi dùng lần đầu", x, box.CenterY() + 38, kInk2);
        }
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, box, i});
        y += kFontRowH;
    }
    Text(UiSize::kCaption, "Thêm phông: chép .ttf/.otf vào thư mục fonts trên thẻ nhớ.", kPad, kBottom - 16, kInk2);
    PageFooter(page_, pages_, true);
}

void SettingsView::Refresh() { Show(); }

bool SettingsView::Back() {
    switch (level_) {
    case Level::kTop:
        return false;
    case Level::kGroup:
        level_ = Level::kTop;
        page_ = 0;
        break;
    case Level::kSheet:
        level_ = Level::kGroup;
        break;
    case Level::kFonts:
        level_ = Level::kGroup;
        page_ = 0;
        break;
    }
    Show();
    return true;
}

SettingsView::Event SettingsView::Touch(int x, int y, Gesture g) {
    changed_ = Setting::kCount;
    if (level_ == Level::kSheet) {
        const Item& it = Groups()[group_].items[sheet_item_];
        if (g == Gesture::kSwipeDown || sheet_.Outside(x, y)) {
            Back();
            return Event::kNone;
        }
        const int i = sheet_.Hit(x, y);
        if (i < 0) return Event::kNone;
        Settings::Get().Set(it.s, i);
        changed_ = it.s;
        level_ = Level::kGroup;
        Show();
        return Event::kChanged;
    }
    if (g == Gesture::kEdgeBack) {
        Back();
        return Event::kNone;
    }
    if (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight) {
        const int next = std::clamp(page_ + (g == Gesture::kSwipeLeft ? 1 : -1), 0, pages_ - 1);
        if (next != page_) {
            page_ = next;
            Show();
        }
        return Event::kNone;
    }
    if (g != Gesture::kTap && g != Gesture::kLongPress) return Event::kNone;
    if (level_ != Level::kTop && BackButton().Hit(x, y, 16)) {
        Back();
        return Event::kNone;
    }
    if (level_ == Level::kTop) {
        for (const Row& r : rows_) {
            if (!r.box.Hit(x, y)) continue;
            const Entry& e = kEntries[r.item];
            if (e.group < 0) return e.screen;
            level_ = Level::kGroup;
            group_ = e.group;
            page_ = 0;
            Show();
            return Event::kNone;
        }
        return Event::kNone;
    }
    if (level_ == Level::kFonts) {
        for (const Row& r : rows_) {
            if (!r.box.Hit(x, y)) continue;
            Settings& cfg = Settings::Get();
            if (r.item < 2) {
                cfg.SetFontName("");
                cfg.Set(Setting::kFontFamily, r.item);
            } else {
                cfg.SetFontName(FontChoices()[r.item]);
            }
            changed_ = Setting::kFontFamily;
            level_ = Level::kGroup;
            page_ = 0;
            Show();
            return Event::kChanged;
        }
        return Event::kNone;
    }
    return TouchGroup(x, y);
}

SettingsView::Event SettingsView::TouchGroup(int x, int y) {
    Settings& cfg = Settings::Get();
    for (const Row& r : rows_) {
        if (!r.box.Hit(x, y)) continue;
        const Item& it = Groups()[group_].items[r.item];
        bool changed = false;
        switch (it.ctl) {
        case Ctl::kSegment: {
            if (it.s == Setting::kBlackDepth && calibrated_vcom_ > 0) return Event::kNone;
            const int i = HitSegment(r.control, cfg.Choices(it.s), x, y);
            if (i >= 0 && i != cfg.Index(it.s)) {
                cfg.Set(it.s, i);
                changed = true;
            }
            break;
        }
        case Ctl::kStepper: {
            const int d = HitStepper(r.control, x, y);
            if (d != 0) changed = cfg.Step(it.s, d);
            break;
        }
        case Ctl::kToggle:
            cfg.Set(it.s, cfg.Index(it.s) == it.on_index ? 1 - it.on_index : it.on_index);
            changed = true;
            break;
        case Ctl::kSheet:
            level_ = Level::kSheet;
            sheet_item_ = r.item;
            OpenSheet(r.item);
            metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, sheet_.Top(), kW, kH - sheet_.Top());
            return Event::kNone;
        case Ctl::kFonts:
            level_ = Level::kFonts;
            page_ = 0;
            Show();
            return Event::kNone;
        case Ctl::kAction:
            return it.event;
        }
        if (!changed) return Event::kNone;
        changed_ = it.s;
        // Only this row changes on the panel.
        Fill(r.box, kWhite);
        Row again = r;
        DrawItem(it, r.box.y, &again);
        metalio_panel_refresh_area(METALIO_REFRESH_GRAY, r.box.x, r.box.y, r.box.w, r.box.h);
        return Event::kChanged;
    }
    return Event::kNone;
}
