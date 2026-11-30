#include "settings_view.h"

#include "fonts.h"
#include "sd_fonts.h"
#include "sleep_image.h"

#include <sys/stat.h>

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

// The first level: groups (index into Groups()), and screens of their own.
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
    {nullptr, "Game Boy", 7, SettingsView::Event::kNone},
    {"KẾT NỐI VÀ HỆ THỐNG", "Wi-Fi", -1, SettingsView::Event::kWifi},
    {nullptr, "Trợ lý AI", -1, SettingsView::Event::kAi},
    {nullptr, "Đồng bộ KOReader", -1, SettingsView::Event::kSync},
    {nullptr, "Thư viện mạng", -1, SettingsView::Event::kOpds},
    {nullptr, "Ngày giờ", -1, SettingsView::Event::kClock},
    {nullptr, "Desk", 6, SettingsView::Event::kNone},
    {nullptr, "Cập nhật phần mềm", -1, SettingsView::Event::kUpdate},
    {nullptr, "Nâng cao", 8, SettingsView::Event::kNone},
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
             {Setting::kTextDarkness, Ctl::kStepper, "nét chữ đậm hay nhạt", {}, 0, ""},
             {Setting::kTextContrast, Ctl::kStepper, "mép chữ sắc hay mềm", {}, 0, ""},
             {Setting::kTextSmooth, Ctl::kToggle, "tắt: chữ chỉ đen trắng, không viền xám", {}, 0},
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
             {Setting::kCount, Ctl::kKeys, "nút bấm, phím chạm, cử chỉ mép trang", {}, 0, "", "Phím và cử chỉ"},
             {Setting::kDailyGoal, Ctl::kStepper, "phút đọc mỗi ngày", {}, 0, ""},
             {Setting::kLibraryView, Ctl::kSegment, "thư viện hiện", {}},
         }},
        {"Màn hình",
         {
             {Setting::kBlackDepth, Ctl::kSegment, "độ đậm của màn (VCOM)", {"Vừa", "Đậm", "Rất đậm"}},
             {Setting::kCleanEvery, Ctl::kSegment, "chớp sạch bóng mờ sau mỗi", {"4 trang", "8 trang", "16 trang", "Không"}},
             {Setting::kSleepScreen, Ctl::kSegment, "khi máy nghỉ hiện", {"Bìa sách", "Trang đang đọc", "Như khi tắt"}},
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
             {Setting::kWakeKeys, Ctl::kSegment, "phím nào làm máy thức dậy",
              {"Nút nguồn", "+ Âm lượng", "+ BOOT"}},
             {Setting::kOffScreen, Ctl::kSheet, "để biết máy đã tắt", {}},
             {Setting::kCount, Ctl::kSleepDir, "nơi lấy ảnh trên thẻ nhớ", {}, 0, "", "Thư mục ảnh"},
             {Setting::kCount, Ctl::kSleepImages, "một ảnh, hoặc ngẫu nhiên", {}, 0, "", "Ảnh khi tắt máy"},
             {Setting::kCount, Ctl::kAction, "đến khi chạm hoặc bấm phím", {}, 0, "", "Xem thử màn hình tắt",
              Event::kOffPreview},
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
        {"Game Boy",
         {
             {Setting::kGameScreen, Ctl::kSegment, "Nhanh: quét liên tục, thử nghiệm", {"Ổn định", "Nhanh"}},
             {Setting::kGameStyle, Ctl::kSegment, "đen trắng chấm: không đọng bóng mờ", {"4 mức xám", "Đen trắng chấm"}},
             {Setting::kGameSwing, Ctl::kSegment, "4 mức xám: nhanh hơn thì hình cũ dễ còn lại", {}},
             {Setting::kGameGrays, Ctl::kSegment, "độ sáng hai mức xám của hình game", {}},
             {Setting::kGameClean, Ctl::kSegment, "chớp sạch bóng mờ vùng hình game", {"Khi đứng yên", "20 giây", "45 giây", "Khi bấm"}},
             {Setting::kGameFps, Ctl::kToggle, "dưới hình game, cập nhật 3 giây một lần", {}, 1},
         }},
        {"Nâng cao",
         {
             {Setting::kWifiTxPower, Ctl::kSheet, "thấp hơn: đỡ tốn pin, sóng yếu hơn", {}},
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
    case 2: return cfg.Index(Setting::kDailyGoal) == 0 ? "Phím và cử chỉ" : "Mục tiêu " + v(Setting::kDailyGoal);
    case 3: return "Làm sạch: " + v(Setting::kCleanEvery);
    case 4: return v(Setting::kLightColor) + " · " + v(Setting::kLightLevel);
    case 5: return "Nghỉ sau " + v(Setting::kStandbyAfter) + " · " + v(Setting::kOffScreen);
    case 6: return "Khi nghỉ: " + v(Setting::kDeskWhen);
    case 7: return v(Setting::kGameScreen) + " · " + v(Setting::kGameStyle);
    case 8: return "Wi-Fi " + v(Setting::kWifiTxPower);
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
    case Ctl::kAction:
    case Ctl::kKeys:
    case Ctl::kSleepImages:
    case Ctl::kSleepDir: return 100;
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
    case Level::kKeys:
        DrawKeys();
        break;
    case Level::kActions:
        DrawActions();
        break;
    case Level::kSleepImages:
        DrawSleepImages();
        break;
    case Level::kSleepDirs:
        DrawSleepDirs();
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
            case Event::kAi: value = status_.ai; break;
            case Event::kOpds: value = status_.opds; break;
            case Event::kClock: value = status_.clock; break;
            case Event::kUpdate: value = status_.version; break;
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
    if (it.ctl == Ctl::kAction || it.ctl == Ctl::kKeys || it.ctl == Ctl::kSleepImages || it.ctl == Ctl::kSleepDir) {
        std::string value;
        if (it.event == Event::kDeskCity) value = status_.desk_city;
        if (it.event == Event::kDeskAgent) value = status_.desk_agent;
        if (it.ctl == Ctl::kSleepImages) {
            value = cfg.OffScreenMode() == OffScreen::kRandom ? "Ngẫu nhiên"
                    : cfg.SleepImage().empty()                 ? "Chưa chọn"
                                                               : cfg.SleepImage();
        }
        if (it.ctl == Ctl::kSleepDir) value = cfg.SleepDir();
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
    case Ctl::kKeys:
    case Ctl::kSleepImages:
    case Ctl::kSleepDir:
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
    case Level::kKeys:
    case Level::kSleepImages:
    case Level::kSleepDirs:
        level_ = Level::kGroup;
        page_ = 0;
        break;
    case Level::kActions:
        level_ = Level::kKeys;
        page_ = keys_page_;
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
        // A tap chooses: a swipe that starts on a choice is not one.
        if (g != Gesture::kTap && g != Gesture::kLongPress) return Event::kNone;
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
    if (level_ == Level::kKeys) return TouchKeys(x, y);
    if (level_ == Level::kActions) {
        for (const Row& r : rows_) {
            if (!r.box.Hit(x, y)) continue;
            KeyMap::Get().Set(key_input_, key_long_, static_cast<KeyMap::Action>(r.item));
            level_ = Level::kKeys;
            page_ = keys_page_;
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
    if (level_ == Level::kSleepDirs) return TouchSleepDirs(x, y);
    if (level_ == Level::kSleepImages) {
        for (const Row& r : rows_) {
            if (!r.box.Hit(x, y)) continue;
            Settings& cfg = Settings::Get();
            if (r.item < 0) { // "Ngẫu nhiên"
                cfg.Set(Setting::kOffScreen, static_cast<int>(OffScreen::kRandom));
            } else {
                cfg.SetSleepImage(sleep_images_[r.item]);
                cfg.Set(Setting::kOffScreen, static_cast<int>(OffScreen::kImage));
            }
            changed_ = Setting::kOffScreen;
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
        case Ctl::kKeys:
            level_ = Level::kKeys;
            page_ = 0;
            Show();
            return Event::kNone;
        case Ctl::kSleepImages:
            sleep_images_ = sleep_image::List();
            level_ = Level::kSleepImages;
            page_ = 0;
            Show();
            return Event::kNone;
        case Ctl::kSleepDir:
            level_ = Level::kSleepDirs;
            OpenSleepDir(cfg.SleepDir()); // where the pictures come from now
            return Event::kNone;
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

// ---- Keys and gestures ------------------------------------------------------

namespace {
constexpr int kKeyRowH = 132;
constexpr int kItemReset = 1000, kItemEdgeLeft = 1001, kItemEdgeRight = 1002, kItemHaptic = 1003,
              kItemTouchHaptic = 1004;
} // namespace

void SettingsView::DrawKeys() {
    Header("Phím và cử chỉ", true);
    const KeyMap& km = KeyMap::Get();
    // Pages: the keys, then the gestures and the reset.
    struct Line {
        int item; // input, or one of kItem...
        int h;
    };
    std::vector<Line> lines;
    for (int i = 0; i < KeyMap::kInputCount; ++i) lines.push_back({i, kKeyRowH});
    lines.push_back({kItemHaptic, 150});
    lines.push_back({kItemTouchHaptic, 150});
    lines.push_back({kItemEdgeLeft, 104});
    lines.push_back({kItemEdgeRight, 104});
    lines.push_back({kItemReset, 92});
    std::vector<int> page_of(lines.size());
    int page = 0, y = kTop;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (y + lines[i].h > kBottom) {
            ++page;
            y = kTop;
        }
        page_of[i] = page;
        y += lines[i].h;
    }
    pages_ = page + 1;
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    y = kTop;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (page_of[i] != page_) continue;
        const int item = lines[i].item;
        const Rect box{kPad, y, kW - 2 * kPad, lines[i].h};
        if (item < KeyMap::kInputCount) {
            const auto in = static_cast<KeyMap::Input>(item);
            Text(UiSize::kBodyBold, KeyMap::InputName(in), box.x, y + 36);
            const bool has_long = KeyMap::HasLong(in);
            const int bw = has_long ? (box.w - 12) / 2 : box.w;
            for (int l = 0; l < (has_long ? 2 : 1); ++l) {
                const Rect b{box.x + l * (bw + 12), y + 52, bw, 66};
                Frame(b, 2, kBlack);
                Text(UiSize::kCaption, l ? "Giữ" : (in == KeyMap::kPower ? "Nhấn (giữ 3 giây: tắt máy)" : "Nhấn"), b.x + 12, b.y + 24, kInk2);
                Text(UiSize::kSmallBold, KeyMap::ActionName(l ? km.Long(in) : km.Short(in)), b.x + 12, b.y + 56, kBlack, kWhite, b.w - 40);
                DrawIcon(Icon::kNext, b.Right() - 30, b.CenterY() - 11, 22, kInk2);
                rows_.push_back({b, b, item * 2 + l});
            }
        } else if (item == kItemReset) {
            const Rect r = ValueRow(y, box.h, "Đặt lại như ban đầu", "các phím và cử chỉ", "");
            rows_.push_back({r, r, item});
        } else if (item == kItemHaptic || item == kItemTouchHaptic) {
            const bool keys = item == kItemHaptic;
            Text(UiSize::kBody, keys ? "Rung khi bấm phím" : "Rung khi chạm màn hình", box.x, y + 40);
            TextRight(UiSize::kCaption, keys ? "nút bấm và phím chạm" : "cả bàn phím trên màn", box.Right(), y + 40, kInk2);
            const Rect c{box.x, y + 62, box.w, 64};
            Segmented(c, {"Tắt", "Nhẹ", "Vừa", "Mạnh"}, keys ? km.Haptic() : km.TouchHaptic());
            HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
            rows_.push_back({box, c, item});
        } else {
            const bool left = item == kItemEdgeLeft;
            Text(UiSize::kBody, left ? "Vuốt dọc mép trái" : "Vuốt dọc mép phải", box.x, box.CenterY() - 4);
            Text(UiSize::kCaption, left ? "trong sách: độ sáng đèn" : "trong sách: màu đèn trắng – vàng", box.x,
                 box.CenterY() + 30, kInk2);
            const Rect t = Toggle(box.Right() - 76, box.CenterY() - 20, left ? km.EdgeBrightness() : km.EdgeWarmth());
            HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
            rows_.push_back({box, t, item});
        }
        y += lines[i].h;
    }
    if (page_ == 0) Text(UiSize::kCaption, "Áp dụng khi đọc sách; ngoài sách phím vẫn để lật, quay lại.", kPad, kBottom - 14, kInk2);
    PageFooter(page_, pages_, true);
}

void SettingsView::DrawActions() {
    const KeyMap& km = KeyMap::Get();
    Header(std::string(KeyMap::InputName(key_input_)) + (key_long_ ? " · giữ" : " · nhấn"), true);
    const KeyMap::Action chosen = key_long_ ? km.Long(key_input_) : km.Short(key_input_);
    constexpr int kRowH = 84;
    const int per_page = (kBottom - kTop) / kRowH;
    const int count = KeyMap::kActionCount;
    pages_ = (count + per_page - 1) / per_page;
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    int y = kTop;
    for (int a = page_ * per_page; a < count && a < (page_ + 1) * per_page; ++a) {
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        Ring(box.x + 18, box.CenterY(), 17, 3, kBlack);
        if (a == chosen) Disc(box.x + 18, box.CenterY(), 9, kBlack);
        TextMiddle(a == chosen ? UiSize::kBodyBold : UiSize::kBody, KeyMap::ActionName(static_cast<KeyMap::Action>(a)),
                   {box.x + 56, box.y, box.w - 56, box.h}, false);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, box, a});
        y += kRowH;
    }
    PageFooter(page_, pages_, true);
}

SettingsView::Event SettingsView::TouchKeys(int x, int y) {
    KeyMap& km = KeyMap::Get();
    for (const Row& r : rows_) {
        if (!r.box.Hit(x, y)) continue;
        if (r.item == kItemReset) {
            km.Reset();
            Show();
        } else if (r.item == kItemHaptic || r.item == kItemTouchHaptic) {
            const bool keys = r.item == kItemHaptic;
            const int i = HitSegment(r.control, 4, x, y);
            if (i < 0 || i == (keys ? km.Haptic() : km.TouchHaptic())) return Event::kNone;
            if (keys) km.SetHaptic(i);
            else km.SetTouchHaptic(i);
            changed_ = Setting::kCount;
            Show();
            return keys ? Event::kHaptic : Event::kTouchHaptic; // the app ticks once at the new strength
        } else if (r.item == kItemEdgeLeft || r.item == kItemEdgeRight) {
            if (r.item == kItemEdgeLeft) km.SetEdgeBrightness(!km.EdgeBrightness());
            else km.SetEdgeWarmth(!km.EdgeWarmth());
            Fill(r.box, kWhite);
            Show();
        } else {
            key_input_ = static_cast<KeyMap::Input>(r.item / 2);
            key_long_ = r.item % 2 == 1;
            keys_page_ = page_;
            level_ = Level::kActions;
            page_ = 0;
            Show();
        }
        return Event::kNone;
    }
    return Event::kNone;
}

// ---- Pictures for the power-off screen --------------------------------------

void SettingsView::DrawSleepImages() {
    const Settings& cfg = Settings::Get();
    char note[32];
    snprintf(note, sizeof(note), "%d ảnh", static_cast<int>(sleep_images_.size()));
    Header("Ảnh khi tắt máy", true, note);
    constexpr int kRowH = 92;
    // "Ngẫu nhiên" first (item -1), then the files.
    const int count = static_cast<int>(sleep_images_.size()) + 1;
    const int per_page = (kBottom - kTop - 60) / kRowH;
    pages_ = std::max(1, (count + per_page - 1) / per_page);
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    const OffScreen mode = cfg.OffScreenMode();
    int y = kTop;
    for (int i = page_ * per_page; i < count && i < (page_ + 1) * per_page; ++i) {
        const int item = i - 1;
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        const bool chosen = item < 0 ? mode == OffScreen::kRandom
                                     : mode == OffScreen::kImage && cfg.SleepImage() == sleep_images_[item];
        Ring(box.x + 18, box.CenterY(), 17, 3, kBlack);
        if (chosen) Disc(box.x + 18, box.CenterY(), 9, kBlack);
        const int x = box.x + 56;
        if (item < 0) {
            Text(chosen ? UiSize::kBodyBold : UiSize::kBody, "Ngẫu nhiên", x, box.CenterY() - 2);
            Text(UiSize::kCaption, "mỗi lần tắt máy một ảnh khác", x, box.CenterY() + 30, kInk2);
        } else {
            TextMiddle(chosen ? UiSize::kBodyBold : UiSize::kBody,
                       EllipsizeLine(Face(UiSize::kBody), sleep_images_[item], box.Right() - x),
                       {x, box.y, box.Right() - x, box.h}, false);
        }
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, box, item});
        y += kRowH;
    }
    if (sleep_images_.empty()) Text(UiSize::kBody, "Thư mục này chưa có ảnh nào.", kPad, y + 60, kInk2);
    Text(UiSize::kCaption, "Thư mục " + cfg.SleepDir() + " · ảnh .jpg, .png, .bmp", kPad, kBottom - 16, kInk2, kWhite,
         kW - 2 * kPad);
    PageFooter(page_, pages_, true);
}

// ---- The folder the pictures come from -------------------------------------

namespace {
// Rows of the folder page besides the sub-folders (their index from 0).
constexpr int kDirUse = -1; // "Dùng thư mục này"
constexpr int kDirUp = -2;  // one folder up

std::string ParentDir(const std::string& dir) {
    const size_t slash = dir.find_last_of('/');
    return slash == 0 || slash == std::string::npos ? "/" : dir.substr(0, slash);
}

std::string ChildDir(const std::string& dir, const std::string& name) {
    return dir == "/" ? "/" + name : dir + "/" + name;
}
} // namespace

void SettingsView::OpenSleepDir(const std::string& dir) {
    browse_dir_ = dir.empty() ? "/" : dir;
    // A folder gone from the card (or no card): the nearest one still there.
    struct stat st = {};
    while (browse_dir_ != "/" && !(stat(sleep_image::FullPath(browse_dir_).c_str(), &st) == 0 && S_ISDIR(st.st_mode))) {
        browse_dir_ = ParentDir(browse_dir_);
    }
    browse_folders_ = sleep_image::Folders(browse_dir_);
    browse_pictures_ = static_cast<int>(sleep_image::ListIn(browse_dir_).size());
    page_ = 0;
    Show();
}

void SettingsView::DrawSleepDirs() {
    const Settings& cfg = Settings::Get();
    Header("Thư mục ảnh", true);
    constexpr int kRowH = 92;
    // "Dùng thư mục này", then "Lên một cấp" (not at the root), then the sub-folders.
    std::vector<int> items = {kDirUse};
    if (browse_dir_ != "/") items.push_back(kDirUp);
    for (int i = 0; i < static_cast<int>(browse_folders_.size()); ++i) items.push_back(i);
    const int count = static_cast<int>(items.size());
    const int top = kTop + 56; // the folder's path above the rows
    const int per_page = (kBottom - top - 60) / kRowH;
    pages_ = std::max(1, (count + per_page - 1) / per_page);
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    Text(UiSize::kSmallBold, EllipsizeLine(Face(UiSize::kSmallBold), "Thẻ nhớ" + (browse_dir_ == "/" ? "" : browse_dir_),
                                           kW - 2 * kPad),
         kPad, kTop + 36);
    int y = top;
    for (int i = page_ * per_page; i < count && i < (page_ + 1) * per_page; ++i) {
        const int item = items[i];
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        const int x = box.x + 56;
        if (item == kDirUse) {
            const bool current = cfg.SleepDir() == browse_dir_;
            DrawIcon(Icon::kCheck, box.x + 4, box.CenterY() - 16, 32, current ? kBlack : kInk2);
            Text(UiSize::kBodyBold, current ? "Đang dùng thư mục này" : "Dùng thư mục này", x, box.CenterY() - 2);
            Text(UiSize::kCaption, std::to_string(browse_pictures_) + " ảnh .jpg, .png, .bmp", x, box.CenterY() + 30,
                 kInk2);
        } else if (item == kDirUp) {
            DrawIcon(Icon::kBack, box.x + 4, box.CenterY() - 16, 32, kBlack);
            TextMiddle(UiSize::kBody, "Lên một cấp", {x, box.y, box.Right() - x, box.h}, false);
        } else {
            DrawIcon(Icon::kFolder, box.x + 4, box.CenterY() - 16, 32, kBlack);
            TextMiddle(UiSize::kBody, EllipsizeLine(Face(UiSize::kBody), browse_folders_[item], box.Right() - x - 40),
                       {x, box.y, box.Right() - x, box.h}, false);
            DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 11, 22, kInk2);
        }
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, box, item});
        y += kRowH;
    }
    PageFooter(page_, pages_, true);
}

SettingsView::Event SettingsView::TouchSleepDirs(int x, int y) {
    for (const Row& r : rows_) {
        if (!r.box.Hit(x, y)) continue;
        if (r.item == kDirUp) {
            OpenSleepDir(ParentDir(browse_dir_));
            return Event::kNone;
        }
        if (r.item >= 0) {
            OpenSleepDir(ChildDir(browse_dir_, browse_folders_[r.item]));
            return Event::kNone;
        }
        // Use it: the pictures of this folder, one at random until one is chosen.
        Settings& cfg = Settings::Get();
        if (cfg.SleepDir() != browse_dir_) {
            cfg.SetSleepDir(browse_dir_);
            cfg.SetSleepImage("");
            cfg.Set(Setting::kOffScreen, static_cast<int>(OffScreen::kRandom));
        }
        changed_ = Setting::kOffScreen;
        level_ = Level::kGroup;
        page_ = 0;
        Show();
        return Event::kChanged;
    }
    return Event::kNone;
}
