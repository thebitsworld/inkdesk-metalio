#include "home_view.h"

#include "pokemon_art.h"
#include "safe_file.h"

#include "Lunar.h"
#include "highlights.h" // INKDESK_NOTES_DIR
#include "metalio_rtc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

using namespace ui;

namespace {

std::string TasksPath() { return std::string(INKDESK_NOTES_DIR) + "/Việc cần làm.md"; }
std::string WordsPath() { return std::string(INKDESK_NOTES_DIR) + "/Từ vựng.md"; }

std::vector<std::string> ReadLines(const std::string& path) {
    std::vector<std::string> lines;
    FILE* f = OpenSafely(path, "r");
    if (f == nullptr) return lines;
    char buf[512];
    std::string l;
    // A line longer than buf comes in pieces: kept whole, or ToggleTask's rewrite would split it.
    while (fgets(buf, sizeof(buf), f)) {
        l += buf;
        if (l.back() != '\n') continue;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        lines.push_back(l);
        l.clear();
    }
    if (!l.empty()) { // the last line, without a newline
        while (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
    }
    fclose(f);
    return lines;
}

Icon SkyIcon(desk::Sky sky, bool day) {
    switch (sky) {
    case desk::Sky::Clear: return day ? Icon::kSun : Icon::kMoon;
    case desk::Sky::PartlyCloudy: return Icon::kPartly;
    case desk::Sky::Cloudy: return Icon::kCloud;
    case desk::Sky::Fog: return Icon::kFog;
    case desk::Sky::Drizzle:
    case desk::Sky::Rain: return Icon::kRain;
    case desk::Sky::Storm: return Icon::kStorm;
    case desk::Sky::Snow: return Icon::kSnow;
    case desk::Sky::Unknown: break;
    }
    return Icon::kCloud;
}

// "Mùng 1 tháng Mười Một", "Rằm tháng Mười", "Tết Nguyên đán", ...
std::string EventName(const desk::CalendarEvent& e) {
    using K = desk::EventKind;
    switch (e.kind) {
    case K::FirstDay: return std::string("Mùng 1 tháng ") + desk::lunarMonthName(e.lunarMonth);
    case K::FullMoon: return std::string("Rằm tháng ") + desk::lunarMonthName(e.lunarMonth);
    default: return e.name;
    }
}

} // namespace

std::vector<HomeView::TaskLine> HomeView::LoadTasks() {
    std::vector<TaskLine> out;
    const std::vector<std::string> lines = ReadLines(TasksPath());
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        size_t p = l.find_first_not_of(" \t");
        if (p == std::string::npos || (l[p] != '-' && l[p] != '*')) continue;
        if (l.compare(p + 1, 4, " [ ]") == 0) out.push_back({false, l.substr(std::min(l.size(), p + 6)), static_cast<int>(i)});
        else if (l.compare(p + 1, 4, " [x]") == 0 || l.compare(p + 1, 4, " [X]") == 0)
            out.push_back({true, l.substr(std::min(l.size(), p + 6)), static_cast<int>(i)});
    }
    return out;
}

void HomeView::ToggleTask(int index) {
    if (index < 0 || index >= static_cast<int>(tasks_.size())) return;
    std::vector<std::string> lines = ReadLines(TasksPath());
    TaskLine& t = tasks_[index];
    if (t.line >= static_cast<int>(lines.size())) return;
    std::string& l = lines[t.line];
    const size_t box = l.find('[');
    if (box == std::string::npos || box + 2 >= l.size()) return;
    const bool done = !t.done;
    l[box + 1] = done ? 'x' : ' ';
    FILE* f = fopen(TmpPathOf(TasksPath()).c_str(), "w");
    if (f == nullptr) return;
    bool ok = true;
    for (const std::string& s : lines) ok = fprintf(f, "%s\n", s.c_str()) > 0 && ok;
    if (!CommitFile(f, TasksPath(), ok)) return;
    t.done = done; // only once the file has it: the screen and the file agree
    Fill(tasks_card_.Inset(3), kWhite);
    DrawTasks(tasks_card_);
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, tasks_card_.x, tasks_card_.y, tasks_card_.w, tasks_card_.h);
}

void HomeView::DrawTasks(const Rect& card) {
    task_rows_.clear();
    int done = 0;
    for (const TaskLine& t : tasks_) done += t.done;
    const int x = card.x + 18, w = card.w - 36;
    int y = card.y + 18 + Ascender(UiSize::kCaption);
    char head[48];
    snprintf(head, sizeof(head), "%d/%d", done, static_cast<int>(tasks_.size()));
    Text(UiSize::kCaption, "VIỆC HÔM NAY", x, y, kInk2);
    if (!tasks_.empty()) TextRight(UiSize::kCaption, head, x + w, y, kInk2);
    y += 18;
    if (tasks_.empty()) {
        for (const std::string& l : Wrap(UiSize::kSmall, "Thêm việc vào tệp Việc cần làm.md trong thư mục ghi chú.", w, 4)) {
            y += LineHeight(UiSize::kSmall);
            Text(UiSize::kSmall, l, x, y, kInk2);
        }
        return;
    }
    // Not done first, at most what fits.
    std::vector<int> order;
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < tasks_.size(); ++i) {
            if (tasks_[i].done == (pass == 1)) order.push_back(static_cast<int>(i));
        }
    }
    constexpr int kRowH = 50;
    task_rows_.assign(tasks_.size(), Rect{});
    for (int i : order) {
        if (y + kRowH > card.Bottom() - 8) break;
        const TaskLine& t = tasks_[i];
        const Rect box{x, y + 12, 26, 26};
        if (t.done) {
            Fill(box, kBlack);
            DrawIcon(Icon::kCheck, box.x + 2, box.y + 2, 22, kWhite, kBlack);
        } else {
            Frame(box, 3, kBlack);
        }
        Text(UiSize::kSmall, t.text, box.Right() + 12, y + 36, t.done ? kInk3 : kBlack, kWhite, w - 40);
        task_rows_[i] = {card.x, y, card.w, kRowH};
        y += kRowH;
    }
}

void HomeView::Show(const Data& d) {
    metalio_panel_clear();
    StatusBar();
    // ---- Clock, dates, the next milestone; the weather at the right ----
    const bool timed = MetalioRtc_TimeValid();
    struct tm t = {};
    const time_t now = time(nullptr);
    localtime_r(&now, &t);
    int y = kStatusH;
    if (timed) {
        char clock[8];
        snprintf(clock, sizeof(clock), "%02d:%02d", t.tm_hour, t.tm_min);
        Text(UiSize::kDigits, clock, kPad, y + 84);
        const int day = t.tm_mday, month = t.tm_mon + 1, year = t.tm_year + 1900;
        char line[96];
        snprintf(line, sizeof(line), "%s, %d tháng %d", desk::weekdayName(t.tm_wday), day, month);
        Text(UiSize::kBody, line, kPad, y + 132);
        const desk::LunarDate l = desk::solarToLunar(day, month, year);
        char can_chi[32];
        desk::canChiOfYear(l.year, can_chi, sizeof(can_chi));
        snprintf(line, sizeof(line), "%d tháng %d%s âm · %s", l.day, l.month, l.leap ? " nhuận" : "", can_chi);
        Text(UiSize::kSmall, line, kPad, y + 168, kInk2);
        const desk::CalendarEvent e = desk::nextCalendarEvent(day, month, year);
        if (e.found) {
            std::string pill = e.daysUntil == 0 ? "Hôm nay · " + EventName(e)
                                                : "Còn " + std::to_string(e.daysUntil) + " ngày · " + EventName(e);
            pill = EllipsizeLine(Face(UiSize::kCaption), pill, 380);
            const Rect r{kPad, y + 186, Width(UiSize::kCaption, pill) + 32, 40};
            RoundFill(r, 20, kBlack);
            TextMiddle(UiSize::kCaption, pill, r, true, kWhite, kBlack);
        }
    } else {
        Text(UiSize::kLargeBold, "Chưa có giờ", kPad, y + 70);
        Text(UiSize::kSmall, "Cài đặt › Ngày giờ, hoặc nối Wi-Fi", kPad, y + 110, kInk2);
    }
    weather_ = {kW - kPad - 230, y + 4, 230, 220};
    const int wr = weather_.Right();
    if (d.weather_valid) {
        const desk::WeatherReport& w = d.weather;
        DrawIcon(SkyIcon(w.sky, w.isDay), wr - 80, y + 14, 80);
        char temp[16];
        snprintf(temp, sizeof(temp), "%d°", w.tempC);
        TextRight(UiSize::kDigits, temp, wr - 92, y + 84);
        char range[64];
        snprintf(range, sizeof(range), "%d–%d° · %s", w.tempMin, w.tempMax, desk::skyLabel(w.sky));
        TextRight(UiSize::kCaption, range, wr, y + 132, kInk2);
        if (!d.place.empty()) TextRight(UiSize::kCaption, d.place, wr, y + 166, kInk2);
    } else {
        DrawIcon(Icon::kCloud, wr - 72, y + 18, 72, kInk3);
        TextRight(UiSize::kCaption, "Chưa có thời tiết", wr, y + 132, kInk2);
        TextRight(UiSize::kCaption, "chạm để lấy (Wi-Fi)", wr, y + 166, kInk2);
    }
    y += 240;
    HLine(0, y, kW, 3, kBlack);
    y += 18;
    // ---- Go on reading ----
    continue_ = {};
    if (!d.book_path.empty() || !d.book_title.empty()) {
        continue_ = {kPad, y, kW - 2 * kPad, 236};
        Frame(continue_, 3, kBlack);
        if (d.draw_cover) d.draw_cover(continue_.x + 14, continue_.y + 12, 150, 212);
        const int x = continue_.x + 186, w = continue_.Right() - 18 - x;
        int ty = continue_.y + 16 + Ascender(UiSize::kCaption);
        Text(UiSize::kCaption, "ĐỌC TIẾP", x, ty, kInk2);
        const std::vector<std::string> title = Wrap(UiSize::kLargeBold, d.book_title, w, 2);
        for (const std::string& l : title) {
            ty += LineHeight(UiSize::kLargeBold) - 2;
            Text(UiSize::kLargeBold, l, x, ty);
        }
        // The chapter when the title takes one line (two leave no room above the bar).
        if (!d.chapter.empty() && title.size() < 2) Text(UiSize::kSmall, d.chapter, x, ty + LineHeight(UiSize::kSmall), kInk2, kWhite, w);
        const int bar_y = continue_.Bottom() - 70;
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", std::max(0, d.progress) / 10);
        const int pw = Width(UiSize::kSmall, pct);
        ProgressBar({x, bar_y, w - pw - 16, 12}, std::max(0, d.progress));
        Text(UiSize::kSmall, pct, x + w - pw, bar_y + 14);
        std::string today = std::to_string(d.today_sec / 60);
        if (d.goal_sec > 0) today += "/" + std::to_string(d.goal_sec / 60);
        today += " phút hôm nay";
        Text(UiSize::kCaption, today, x, continue_.Bottom() - 22, kInk2);
        y = continue_.Bottom() + 16;
    }
    // ---- Tasks and a word, side by side ----
    const int half = (kW - 2 * kPad - 16) / 2;
    tasks_card_ = {kPad, y, half, 262};
    word_ = {kPad + half + 16, y, half, 262};
    Frame(tasks_card_, 3, kBlack);
    Frame(word_, 3, kBlack);
    tasks_ = LoadTasks();
    DrawTasks(tasks_card_);
    word_is_pokemon_ = d.pokemon;
    if (d.pokemon) {
        // The Pokémon companion: its picture, name, level and HP, and what waits.
        const int x = word_.x + 18, w = word_.w - 36;
        Text(UiSize::kCaption, "POKÉMON", x, word_.y + 18 + Ascender(UiSize::kCaption), kInk2);
        if (!pokemon_art::DrawHero(d.pokemon_species, word_.x + 12, word_.y + 40, word_.w - 24, 90, 2)) {
            Disc(word_.CenterX(), word_.y + 85, 40, kTrack);
        }
        int py = word_.y + 160;
        Text(UiSize::kBodyBold, d.pokemon_name, x, py, kBlack, kWhite, w);
        py += 26;
        Text(UiSize::kSmall, "Cấp " + std::to_string(d.pokemon_level), x, py, kInk2);
        ProgressBar({x, py + 12, w, 10}, d.pokemon_max_hp > 0 ? d.pokemon_hp * 1000 / d.pokemon_max_hp : 0);
        if (!d.pokemon_notice.empty()) {
            const Rect pill{word_.x + 10, word_.Bottom() - 44, word_.w - 20, 34};
            RoundFill(pill, 17, kBlack);
            TextMiddle(UiSize::kCaption, "! " + d.pokemon_notice, pill, true, kWhite, kBlack);
        }
    } else {
        const std::vector<std::string> lines = ReadLines(WordsPath());
        std::vector<const std::string*> words;
        for (const std::string& l : lines) {
            if (l.rfind("- **", 0) == 0) words.push_back(&l);
        }
        const int x = word_.x + 18, w = word_.w - 36;
        int wy = word_.y + 18 + Ascender(UiSize::kCaption);
        Text(UiSize::kCaption, "TỪ HÔM NAY", x, wy, kInk2);
        if (words.empty()) {
            for (const std::string& l : Wrap(UiSize::kSmall, "Tra từ khi đọc rồi chạm Lưu: từ sẽ hiện ở đây.", w, 4)) {
                wy += LineHeight(UiSize::kSmall);
                Text(UiSize::kSmall, l, x, wy + 18, kInk2);
            }
        } else {
            const std::string& l = *words[(t.tm_yday + t.tm_year) % words.size()];
            const size_t end = l.find("**", 4);
            const std::string head = l.substr(4, end == std::string::npos ? std::string::npos : end - 4);
            std::string rest = end == std::string::npos ? "" : l.substr(end + 2);
            if (!rest.empty() && rest[0] == ':') rest.erase(0, 1);
            std::string from;
            const size_t src = rest.rfind(" _(");
            if (src != std::string::npos) {
                from = rest.substr(src + 3);
                if (from.size() > 2) from.resize(from.size() - 2);
                rest.resize(src);
            }
            wy += 54;
            Text(UiSize::kLargeBold, head, x, wy, kBlack, kWhite, w);
            for (const std::string& gl : Wrap(UiSize::kSmall, rest, w, 3)) {
                wy += LineHeight(UiSize::kSmall);
                Text(UiSize::kSmall, gl, x, wy);
            }
            if (!from.empty()) Text(UiSize::kCaption, "từ " + from, x, word_.Bottom() - 20, kInk2, kWhite, w);
        }
    }
    y += 262 + 16;
    // ---- The last 7 days ----
    stats_ = {kPad, y, kW - 2 * kPad, std::min(196, kTabBarY - 12 - y)};
    Frame(stats_, 3, kBlack);
    {
        const int x = stats_.x + 18, w = stats_.w - 36;
        const int sy = stats_.y + 18 + Ascender(UiSize::kCaption);
        Text(UiSize::kCaption, "7 NGÀY ĐỌC", x, sy, kInk2);
        if (d.streak > 0) TextRight(UiSize::kCaption, "chuỗi " + std::to_string(d.streak) + " ngày", x + w, sy, kInk2);
        uint32_t most = std::max<uint32_t>(d.goal_sec, 60);
        for (uint32_t s : d.week_sec) most = std::max(most, s);
        static const char* const kDays[] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};
        const int bars_top = sy + 14, bars_h = stats_.Bottom() - 44 - bars_top;
        const int bw = (w - 6 * 16) / 7;
        for (int i = 0; i < 7; ++i) {
            const int bx = x + i * (bw + 16);
            const int h = static_cast<int>(static_cast<uint64_t>(d.week_sec[i]) * bars_h / most);
            if (h > 0) Fill({bx, bars_top + bars_h - h, bw, h}, i == 6 ? kBlack : kInk2);
            HLine(bx, bars_top + bars_h, bw, 2, kInk3);
            const int wd = ((t.tm_wday - (6 - i)) % 7 + 7) % 7;
            TextCenter(i == 6 ? UiSize::kSmallBold : UiSize::kCaption, kDays[wd], bx + bw / 2, stats_.Bottom() - 14,
                       i == 6 ? kBlack : kInk2);
        }
        if (d.goal_sec > 0) {
            // The goal as a dotted line.
            const int gy = bars_top + bars_h - static_cast<int>(static_cast<uint64_t>(d.goal_sec) * bars_h / most);
            for (int gx = x; gx < x + w; gx += 12) Fill({gx, gy, 6, 2}, kBlack);
        }
    }
    TabBar(Tab::kToday);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

HomeView::Item HomeView::Hit(int x, int y) {
    if (continue_.Hit(x, y)) return Item::kContinue;
    for (size_t i = 0; i < task_rows_.size(); ++i) {
        if (task_rows_[i].Hit(x, y)) {
            task_ = static_cast<int>(i);
            return Item::kTask;
        }
    }
    if (stats_.Hit(x, y)) return Item::kStats;
    if (weather_.Hit(x, y)) return Item::kWeather;
    if (word_.Hit(x, y)) return word_is_pokemon_ ? Item::kPokemon : Item::kWord;
    return Item::kNone;
}
