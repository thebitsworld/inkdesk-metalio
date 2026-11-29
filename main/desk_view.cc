#include "desk_view.h"

#include "Lunar.h"
#include "desk_service.h"
#include "metalio_rtc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

using namespace ui;

namespace {

int W() { return metalio_panel_width(); }
int H() { return metalio_panel_height(); }

struct tm LocalNow() {
    struct tm t = {};
    const time_t now = time(nullptr);
    localtime_r(&now, &t);
    return t;
}

std::string HourMinute(uint32_t epoch) {
    if (epoch == 0) return "–";
    const time_t t = epoch;
    struct tm l = {};
    localtime_r(&t, &l);
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", l.tm_hour, l.tm_min);
    return buf;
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

std::string EventName(const desk::CalendarEvent& e) {
    using K = desk::EventKind;
    switch (e.kind) {
    case K::FirstDay: return std::string("Mùng 1 tháng ") + desk::lunarMonthName(e.lunarMonth) + " âm";
    case K::FullMoon: return std::string("Rằm tháng ") + desk::lunarMonthName(e.lunarMonth) + " âm";
    default: return e.name;
    }
}

const char* AqiText(int level) {
    static const char* const kText[] = {"tốt", "trung bình", "kém với người nhạy cảm", "kém", "rất kém", "nguy hại"};
    return level >= 0 && level <= 5 ? kText[level] : "";
}

// A 270° gauge, centred in `r`, with its label, value and note inside.
void Gauge(const Rect& r, int percent, const std::string& label, const std::string& value, const std::string& note,
           int stroke) {
    const float size = static_cast<float>(std::min(r.w, r.h));
    const float x = r.x + (r.w - size) / 2, y = r.y + (r.h - size) / 2;
    const float rad = (size - stroke) / 2 - 1;
    Shape(x, y, size, size, static_cast<float>(stroke)).Arc(size / 2, size / 2, rad, 135, 405).Draw(kTrack);
    if (percent > 0) {
        Shape(x, y, size, size, static_cast<float>(stroke))
            .Arc(size / 2, size / 2, rad, 135, 135 + 270.0f * std::min(percent, 100) / 100)
            .Draw(kBlack);
    }
    const int cx = static_cast<int>(x + size / 2), cy = static_cast<int>(y + size / 2);
    TextCenter(UiSize::kSmall, label, cx, cy - static_cast<int>(size * 0.16f), kInk2);
    TextCenter(size > 220 ? UiSize::kDigits : UiSize::kTitle, value, cx, cy + static_cast<int>(size * 0.12f));
    TextCenter(UiSize::kCaption, note, cx, cy + static_cast<int>(size * 0.27f), kInk2, kWhite, static_cast<int>(size * 0.7f));
}

} // namespace

// ---- Shared parts --------------------------------------------------------------

int DeskView::DrawClockBlock(int x, int y, int w, bool big) {
    const int mid = x + w / 2; // everything centred in [x, x + w)
    const bool timed = MetalioRtc_TimeValid();
    const struct tm t = LocalNow();
    char clock[8] = "--:--";
    if (timed) snprintf(clock, sizeof(clock), "%02d:%02d", t.tm_hour, t.tm_min);
    const int digit_h = Ascender(UiSize::kClock) * 7 / 10;
    const int base = y + digit_h + 8;
    const int cw = Width(UiSize::kClock, clock);
    clock_area_ = {mid - cw / 2 - 12, y, cw + 24, digit_h + 32};
    Text(UiSize::kClock, clock, mid - cw / 2, base);
    int cy = base + 4;
    if (!timed) {
        cy += 52;
        TextCenter(UiSize::kBody, "Chưa có giờ: Cài đặt › Ngày giờ, hoặc nối Wi-Fi", mid, cy, kInk2, kWhite, w);
        return cy + 20;
    }
    const int day = t.tm_mday, month = t.tm_mon + 1, year = t.tm_year + 1900;
    char line[96];
    snprintf(line, sizeof(line), "%s, %d tháng %d năm %d", desk::weekdayName(t.tm_wday), day, month, year);
    cy += big ? 56 : 50;
    TextCenter(UiSize::kLarge, line, mid, cy, kBlack, kWhite, w);
    const desk::LunarDate l = desk::solarToLunar(day, month, year);
    char year_cc[32], month_cc[32], day_cc[32];
    desk::canChiOfYear(l.year, year_cc, sizeof(year_cc));
    desk::canChiOfMonth(l, month_cc, sizeof(month_cc));
    desk::canChiOfDay(desk::julianDay(day, month, year), day_cc, sizeof(day_cc));
    snprintf(line, sizeof(line), "%d tháng %d%s âm lịch · năm %s", l.day, l.month, l.leap ? " nhuận" : "", year_cc);
    cy += 46;
    TextCenter(UiSize::kBody, line, mid, cy, kBlack, kWhite, w);
    snprintf(line, sizeof(line), "ngày %s · tháng %s", day_cc, month_cc);
    cy += 38;
    TextCenter(UiSize::kSmall, line, mid, cy, kInk2, kWhite, w);
    const desk::CalendarEvent e = desk::nextCalendarEvent(day, month, year);
    if (e.found) {
        const std::string pill =
            (e.daysUntil == 0 ? std::string("Hôm nay") : "Còn " + std::to_string(e.daysUntil) + " ngày") + " · " + EventName(e);
        const int pw = std::min(Width(UiSize::kSmall, pill) + 36, w);
        const Rect r{mid - pw / 2, cy + 18, pw, 48};
        RoundFill(r, 24, kBlack);
        TextMiddle(UiSize::kSmall, pill, r, true, kWhite, kBlack);
        cy = r.Bottom();
    }
    return cy;
}

void DeskView::DrawWeatherCard(const Rect& r, bool compact) {
    RoundFrame(r, 20, 3, kBlack);
    DeskService& ds = DeskService::Get();
    const desk::WeatherReport& w = ds.Weather();
    if (!ds.HasWeather()) {
        DrawIcon(Icon::kCloud, r.x + 24, r.y + 28, 80, kInk3);
        Text(UiSize::kBodyBold, "Chưa có thời tiết", r.x + 128, r.y + 66);
        Text(UiSize::kSmall, "Lấy qua Wi-Fi đã lưu khi mở Desk", r.x + 128, r.y + 104, kInk2, kWhite, r.w - 148);
        return;
    }
    const int icon = compact ? 84 : 96;
    DrawIcon(SkyIcon(w.sky, w.isDay), r.x + 20, r.y + 20, icon);
    char temp[16];
    snprintf(temp, sizeof(temp), "%d°", w.tempC);
    const int tx = r.x + 24 + icon + 16;
    Text(UiSize::kDigits, temp, tx, r.y + 88);
    char line[64];
    snprintf(line, sizeof(line), "%s · %d° / %d°", desk::skyLabel(w.sky), w.tempMin, w.tempMax);
    Text(UiSize::kSmall, line, tx, r.y + 128, kInk2);
    // Rain and air at the right.
    char rain[64] = "";
    desk::rainHint(w, DeskService::Now(), rain, sizeof(rain));
    const int right = r.Right() - 20;
    if (rain[0]) TextRight(UiSize::kCaption, rain, right, r.y + 46, kBlack);
    if (w.aqi >= 0) {
        snprintf(line, sizeof(line), "Không khí AQI %d", w.aqi);
        TextRight(UiSize::kCaption, line, right, r.y + 80);
        TextRight(UiSize::kCaption, AqiText(desk::aqiLevel(w.aqi)), right, r.y + 112, kInk2);
    }
    // Every 3 hours.
    const int top = r.y + 150;
    HLine(r.x + 20, top, r.w - 40, 1, kRule);
    const int slots = 4, sw = (r.w - 40) / slots;
    for (int i = 0; i < slots; ++i) {
        const int k = (i + 1) * 3 - 1; // 2, 5, 8, 11 hours from now
        if (k >= desk::kForecastHours) break;
        const int cx = r.x + 20 + i * sw + sw / 2;
        char hour[8];
        snprintf(hour, sizeof(hour), "%dh", (w.firstHour + k) % 24);
        TextCenter(UiSize::kCaption, hour, cx, top + 30, kInk2);
        DrawIcon(SkyIcon(w.hourly[k], true), cx - 20, top + 38, 40);
        snprintf(temp, sizeof(temp), "%d°", w.hourlyTemp[k]);
        TextCenter(UiSize::kBodyBold, temp, cx, top + 112);
    }
}

void DeskView::DrawPcStrip(int x, int y, int w) {
    DeskService& ds = DeskService::Get();
    HLine(x, y, w, 1, kRule);
    if (!ds.HasPc()) {
        const std::string hint = ds.Agent().empty() ? "Máy tính: chạy desk_agent.py trên PC, rồi nhập địa chỉ ở Cài đặt › Desk"
                                                    : "Máy tính: chưa có số liệu từ " + ds.Agent();
        int ty = y + 10;
        for (const std::string& l : Wrap(UiSize::kCaption, hint, w, 2)) {
            ty += LineHeight(UiSize::kCaption);
            Text(UiSize::kCaption, l, x, ty, kInk2);
        }
        return;
    }
    const desk::AgentStats& pc = ds.Pc();
    struct B {
        const char* label;
        int pct;
        std::string note;
    };
    char ram[32];
    desk::formatSize(pc.ramUsedGb, pc.ramTotalGb, ram, sizeof(ram));
    std::vector<B> bars = {{"CPU", pc.cpuPct, pc.host}, {"RAM", desk::percentOf(pc.ramUsedGb, pc.ramTotalGb), ram}};
    if (pc.claude.sessionKnown) {
        bars.push_back({w >= 600 ? "Claude 5h" : "Claude", pc.claude.sessionPct,
                        "đặt lại " + HourMinute(pc.claude.sessionReset)});
    } else if (pc.diskCount > 0) {
        char disk[32];
        desk::formatSize(pc.disks[0].usedGb, pc.disks[0].totalGb, disk, sizeof(disk));
        bars.push_back({pc.disks[0].name, desk::percentOf(pc.disks[0].usedGb, pc.disks[0].totalGb), disk});
    }
    const int gap = 24, bw = (w - gap * (static_cast<int>(bars.size()) - 1)) / static_cast<int>(bars.size());
    for (size_t i = 0; i < bars.size(); ++i) {
        const int bx = x + static_cast<int>(i) * (bw + gap);
        Text(UiSize::kSmall, bars[i].label, bx, y + 40);
        TextRight(UiSize::kSmallBold, std::to_string(bars[i].pct) + "%", bx + bw, y + 40);
        ProgressBar({bx, y + 52, bw, 16}, bars[i].pct * 10, true);
        Text(UiSize::kCaption, bars[i].note, bx, y + 98, kInk2, kWhite, bw);
    }
}

void DeskView::DrawBookAndTasks(const Rect& r, const Data& d) {
    const int half = (r.w - 24) / 2;
    int y = r.y + Ascender(UiSize::kCaption) + 4;
    Text(UiSize::kCaption, "ĐANG ĐỌC", r.x, y, kInk2);
    if (d.book_title.empty()) {
        Text(UiSize::kSmall, "Chưa đọc cuốn nào", r.x, y + 40, kInk2);
    } else {
        int by = y;
        for (const std::string& l : Wrap(UiSize::kBodyBold, d.book_title, half, 2)) {
            by += LineHeight(UiSize::kBodyBold);
            Text(UiSize::kBodyBold, l, r.x, by);
        }
        std::string line = std::to_string(std::max(0, d.progress) / 10) + "% · " + std::to_string(d.today_sec / 60);
        if (d.goal_sec) line += "/" + std::to_string(d.goal_sec / 60);
        line += " phút hôm nay";
        Text(UiSize::kCaption, line, r.x, by + 36, kInk2, kWhite, half);
    }
    const int tx = r.x + half + 24;
    Fill({tx - 13, r.y, 1, r.h}, kRule);
    int done = 0;
    for (const auto& t : d.tasks) done += t.done;
    std::string head = "VIỆC HÔM NAY";
    if (!d.tasks.empty()) head += " · " + std::to_string(done) + "/" + std::to_string(d.tasks.size());
    Text(UiSize::kCaption, head, tx, y, kInk2);
    int ty = y + 4;
    int shown = 0;
    for (const auto& t : d.tasks) {
        if (t.done || ty + 44 > r.Bottom()) continue;
        Frame({tx, ty + 14, 22, 22}, 3, kBlack);
        Text(UiSize::kSmall, t.text, tx + 34, ty + 35, kBlack, kWhite, half - 34);
        ty += 44;
        ++shown;
    }
    if (shown == 0) Text(UiSize::kSmall, d.tasks.empty() ? "Không có việc" : "Xong hết rồi", tx, y + 40, kInk2);
}

void DeskView::DrawFooter() {
    static const char* const kNames[] = {"Chính", "Tháng", "Máy tính", "Pomodoro"};
    const int y = H() - 64;
    HLine(kPad, y, W() - 2 * kPad, 1, kRule);
    Text(UiSize::kCaption, "‹ vuốt đổi trang ›", kPad, y + 40, kInk2);
    PageDots(W() / 2 + 30, y + 30, static_cast<int>(Page::kCount), static_cast<int>(page_));
    char right[32];
    snprintf(right, sizeof(right), "%s · %d/%d", kNames[static_cast<int>(page_)], static_cast<int>(page_) + 1,
             static_cast<int>(Page::kCount));
    TextRight(UiSize::kCaption, right, W() - kPad, y + 40, kInk2);
}

static void DeskStatus(int width) {
    DeskService& ds = DeskService::Get();
    const std::string place = ds.Place().empty() ? "DESK" : "DESK · " + ds.Place();
    Text(UiSize::kCaption, place, kPad, 34, kInk2);
    std::string right;
    if (ds.Weather().valid) right = "cập nhật " + HourMinute(ds.Weather().fetchedAt);
    const metalio_battery_t b = metalio_battery();
    if (b.level >= 0) {
        if (!right.empty()) right += " · ";
        right += (b.charging ? "Đang sạc " : "Pin ") + std::to_string(b.level) + "%";
    }
    TextRight(UiSize::kCaption, right, width - kPad, 34, kInk2);
}

// ---- Pages ------------------------------------------------------------------------

void DeskView::DrawMain(const Data& d) {
    DeskStatus(W());
    int y = DrawClockBlock(kPad, 56, W() - 2 * kPad, true) + 24;
    DrawWeatherCard({kPad, y, W() - 2 * kPad, 290}, false);
    y += 290 + 24;
    DrawBookAndTasks({kPad, y, W() - 2 * kPad, 150}, d);
    y += 150 + 12;
    DrawPcStrip(kPad, y, W() - 2 * kPad);
    if (!d.note.empty()) Text(UiSize::kCaption, d.note, kPad, H() - 84, kBlack, kWhite, W() - 2 * kPad);
    DrawFooter();
}

void DeskView::DrawLandscape(const Data& d) {
    constexpr int kSplit = 600;
    DeskStatus(W());
    const int bottom = DrawClockBlock(kPad, 50, kSplit - kPad - 30, true);
    Fill({kSplit, 56, 2, H() - 90}, kBlack);
    if (!d.book_title.empty() && bottom < H() - 100) {
        HLine(kPad, H() - 104, kSplit - kPad - 30, 1, kRule);
        Text(UiSize::kCaption, "ĐANG ĐỌC", kPad, H() - 72, kInk2);
        const std::string line = d.book_title + " · " + std::to_string(std::max(0, d.progress) / 10) + "%";
        Text(UiSize::kSmall, line, kPad, H() - 34, kBlack, kWhite, kSplit - kPad - 30);
    }
    const int x = kSplit + 32, w = W() - kPad - x;
    DrawWeatherCard({x, 56, w, 290}, true);
    DrawPcStrip(x, 370, w);
    if (!d.note.empty()) Text(UiSize::kCaption, d.note, x, H() - 34, kBlack, kWhite, w);
    else TextRight(UiSize::kCaption, "Chạm để mở", W() - kPad, H() - 34, kInk3);
}

void DeskView::DrawMonth() {
    DeskStatus(W());
    const struct tm now = LocalNow();
    int month = now.tm_mon + 1 + month_offset_, year = now.tm_year + 1900;
    while (month > 12) { month -= 12; ++year; }
    while (month < 1) { month += 12; --year; }
    const int32_t first = desk::julianDay(1, month, year);
    int next_m = month + 1, next_y = year;
    if (next_m > 12) { next_m = 1; ++next_y; }
    const int days = desk::julianDay(1, next_m, next_y) - first;
    const desk::LunarDate l_first = desk::solarToLunar(1, month, year), l_last = desk::solarToLunar(days, month, year);
    char cc[32];
    desk::canChiOfYear(l_last.year, cc, sizeof(cc));
    char title[32], sub[96];
    snprintf(title, sizeof(title), "Tháng %d", month);
    if (l_first.month == l_last.month) snprintf(sub, sizeof(sub), "%d · tháng %d âm, năm %s", year, l_first.month, cc);
    else snprintf(sub, sizeof(sub), "%d · tháng %d–%d âm, năm %s", year, l_first.month, l_last.month, cc);
    Text(UiSize::kHuge, title, kPad, 112);
    Text(UiSize::kSmall, sub, kPad, 152, kInk2);
    prev_month_ = {W() - kPad - 140, 64, 64, 64};
    next_month_ = {W() - kPad - 64, 64, 64, 64};
    for (const Rect* r : {&prev_month_, &next_month_}) {
        Ring(r->CenterX(), r->CenterY(), 32, 3, kBlack);
        DrawIcon(r == &prev_month_ ? Icon::kBack : Icon::kNext, r->CenterX() - 15, r->CenterY() - 15, 30);
    }
    HLine(kPad, 172, W() - 2 * kPad, 3, kBlack);
    // The grid, Monday first.
    static const char* const kHead[] = {"T2", "T3", "T4", "T5", "T6", "T7", "CN"};
    const int cw = (W() - 2 * kPad) / 7, top = 214, rh = 90;
    for (int c = 0; c < 7; ++c) TextCenter(UiSize::kCaption, kHead[c], kPad + c * cw + cw / 2, top - 6, kInk2);
    const int lead = (desk::weekdayOf(first) + 6) % 7; // Monday 0
    const bool this_month = month_offset_ == 0;
    for (int d = 1; d <= days; ++d) {
        const int cell = lead + d - 1, col = cell % 7, row = cell / 7;
        const Rect r{kPad + col * cw + 3, top + 6 + row * rh, cw - 6, rh - 6};
        const bool today = this_month && d == now.tm_mday;
        if (today) RoundFill(r, 14, kBlack);
        const uint8_t ink = today ? kWhite : kBlack, paper = today ? kBlack : kWhite;
        TextCenter(col == 6 || today ? UiSize::kBodyBold : UiSize::kBody, std::to_string(d), r.CenterX(), r.y + 42, ink, paper);
        const desk::LunarDate l = desk::solarToLunar(d, month, year);
        const bool first_day = l.day == 1;
        const std::string lunar = first_day ? std::to_string(l.day) + "/" + std::to_string(l.month) : std::to_string(l.day);
        TextCenter(first_day || l.day == 15 ? UiSize::kSmallBold : UiSize::kCaption, lunar, r.CenterX(), r.y + 74,
                   today ? kWhite : (first_day || l.day == 15 ? kBlack : kInk2), paper);
    }
    int y = top + 6 + ((lead + days + 6) / 7) * rh + 16;
    HLine(kPad, y, W() - 2 * kPad, 1, kRule);
    // Today (this month) or the month's first milestones.
    int day = now.tm_mday, m = now.tm_mon + 1, yr = now.tm_year + 1900;
    if (this_month) {
        const desk::LunarDate l = desk::solarToLunar(day, m, yr);
        char dcc[32], mcc[32], ycc[32], line[128];
        desk::canChiOfDay(desk::julianDay(day, m, yr), dcc, sizeof(dcc));
        desk::canChiOfMonth(l, mcc, sizeof(mcc));
        desk::canChiOfYear(l.year, ycc, sizeof(ycc));
        snprintf(line, sizeof(line), "HÔM NAY · %d/%d ÂM", l.day, l.month);
        Text(UiSize::kCaption, line, kPad, y + 34, kInk2);
        snprintf(line, sizeof(line), "Ngày %s · tháng %s · năm %s", dcc, mcc, ycc);
        Text(UiSize::kSmall, line, kPad, y + 72, kBlack, kWhite, W() - 2 * kPad);
        Text(UiSize::kCaption, "GIỜ HOÀNG ĐẠO", kPad, y + 116, kInk2);
        const uint16_t hours = desk::auspiciousHours(desk::julianDay(day, m, yr));
        int hx = kPad;
        const int chip_w = (W() - 2 * kPad - 5 * 10) / 6;
        for (int b = 0; b < 12; ++b) {
            if (!(hours & (1u << b))) continue;
            const Rect r{hx, y + 130, chip_w, 70};
            RoundFrame(r, 12, 2, kBlack);
            TextCenter(UiSize::kSmallBold, desk::branchName(b), r.CenterX(), r.y + 32);
            char range[16];
            const int start = (b * 2 + 23) % 24;
            snprintf(range, sizeof(range), "%d–%dh", start, (start + 2) % 24);
            TextCenter(UiSize::kCaption, range, r.CenterX(), r.y + 60, kInk2);
            hx += chip_w + 10;
        }
        y += 220;
    } else {
        day = 1;
        m = month;
        yr = year;
    }
    Text(UiSize::kCaption, "SẮP TỚI", kPad, y + 30, kInk2);
    int32_t from = desk::julianDay(day, m, yr), offset = 0;
    const int32_t today_jdn = desk::julianDay(now.tm_mday, now.tm_mon + 1, now.tm_year + 1900);
    static const char* const kDays[] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};
    for (int i = 0; i < 2 && y + 40 + 30 < H() - 64; ++i) {
        int dd, mm, yy;
        desk::gregorianFromJulianDay(from + offset, dd, mm, yy);
        const desk::CalendarEvent e = desk::nextCalendarEvent(dd, mm, yy, 60);
        if (!e.found) break;
        const int32_t at = from + offset + e.daysUntil;
        desk::gregorianFromJulianDay(at, dd, mm, yy);
        char when[48];
        const int until = at - today_jdn;
        if (until > 0) snprintf(when, sizeof(when), "%s %d/%d · còn %d ngày", kDays[desk::weekdayOf(at)], dd, mm, until);
        else snprintf(when, sizeof(when), "%s %d/%d", kDays[desk::weekdayOf(at)], dd, mm);
        y += 40;
        Text(UiSize::kSmall, EventName(e), kPad, y + 30, kBlack, kWhite, 340);
        TextRight(UiSize::kSmall, when, W() - kPad, y + 30, kInk2);
        offset += e.daysUntil + 1;
    }
    DrawFooter();
}

void DeskView::DrawPc() {
    DeskStatus(W());
    DeskService& ds = DeskService::Get();
    const desk::AgentStats& pc = ds.Pc();
    Text(UiSize::kHuge, "Máy tính", kPad, 112);
    Text(UiSize::kSmall, pc.valid ? std::string(pc.host) : "desk-agent", kPad, 152, kInk2);
    if (pc.valid) TextRight(UiSize::kSmall, "nhận lúc " + HourMinute(pc.receivedAt), W() - kPad, 112, kInk2);
    HLine(kPad, 172, W() - 2 * kPad, 3, kBlack);
    if (!pc.valid) {
        int y = 230;
        const std::string help =
            "Chạy desk_agent.py trên máy tính (thư mục tools/desk-agent của xteink-pokemon-game, cùng chương trình với "
            "X4 Pro), rồi nhập địa chỉ máy tính ở Cài đặt › Desk › Máy tính, ví dụ 192.168.1.20. Máy sẽ lấy số liệu mỗi "
            "phút khi đang sạc và mở trang này.";
        for (const std::string& l : Wrap(UiSize::kBody, help, W() - 2 * kPad, 12)) {
            Text(UiSize::kBody, l, kPad, y);
            y += LineHeight(UiSize::kBody) + 4;
        }
        if (!ds.Agent().empty()) Text(UiSize::kSmall, "Địa chỉ: " + ds.Agent() + " (chưa trả lời)", kPad, y + 30, kInk2);
        DrawFooter();
        return;
    }
    char ram[32];
    desk::formatSize(pc.ramUsedGb, pc.ramTotalGb, ram, sizeof(ram));
    const int gw = (W() - 2 * kPad) / 2;
    Gauge({kPad, 196, gw, 260}, pc.cpuPct, "CPU", std::to_string(pc.cpuPct) + "%", "", 18);
    const int ram_pct = desk::percentOf(pc.ramUsedGb, pc.ramTotalGb);
    Gauge({kPad + gw, 196, gw, 260}, ram_pct, "RAM", std::to_string(ram_pct) + "%", ram, 18);
    int y = 476;
    auto row = [&](const std::string& k, const std::string& v) {
        Text(UiSize::kBody, k, kPad, y + 40, kInk2);
        TextRight(UiSize::kBodyBold, v, W() - kPad, y + 40);
        HLine(kPad, y + 60, W() - 2 * kPad, 1, kRule);
        y += 62;
    };
    for (int i = 0; i < std::min(pc.diskCount, 2); ++i) {
        char size[32];
        desk::formatSize(pc.disks[i].usedGb, pc.disks[i].totalGb, size, sizeof(size));
        row(std::string("Ổ ") + pc.disks[i].name, size);
    }
    char down[24], up[24], uptime[32];
    desk::formatRate(pc.netDownBps, down, sizeof(down));
    desk::formatRate(pc.netUpBps, up, sizeof(up));
    desk::formatUptime(pc.uptimeSec, uptime, sizeof(uptime));
    row("Mạng", std::string("xuống ") + down + " · lên " + up);
    row("Đã bật", uptime);
    // Claude usage.
    const Rect card{kPad, y + 16, W() - 2 * kPad, H() - 90 - (y + 16)};
    if (card.h > 160) {
        RoundFrame(card, 20, 3, kBlack);
        Text(UiSize::kCaption, "MỨC DÙNG CLAUDE", card.x + 20, card.y + 34, kInk2);
        if (!pc.claude.known) {
            Text(UiSize::kSmall, "Chưa có số liệu (cần Claude Code trên máy tính)", card.x + 20, card.y + 80, kInk2);
        } else {
            const int size = std::min(card.h - 60, (card.w - 40) / 2);
            const int gy = card.y + 46;
            const std::string s_pct = pc.claude.sessionKnown ? std::to_string(pc.claude.sessionPct) + "%" : "–";
            const std::string w_pct = pc.claude.weekKnown ? std::to_string(pc.claude.weekPct) + "%" : "–";
            Gauge({card.x + 20, gy, (card.w - 40) / 2, size}, pc.claude.sessionKnown ? pc.claude.sessionPct : 0, "5 giờ",
                  s_pct, "đặt lại " + HourMinute(pc.claude.sessionReset), 14);
            Gauge({card.x + 20 + (card.w - 40) / 2, gy, (card.w - 40) / 2, size}, pc.claude.weekKnown ? pc.claude.weekPct : 0,
                  "Tuần", w_pct, "đặt lại " + HourMinute(pc.claude.weekReset), 14);
        }
    }
    DrawFooter();
}

void DeskView::DrawPomodoro() {
    DeskStatus(W());
    desk::Pomodoro& p = DeskService::Get().Pomodoro();
    const uint32_t now = DeskService::Seconds();
    p.update(now);
    Text(UiSize::kHuge, "Pomodoro", kPad, 112);
    char sub[64];
    if (p.phase() == desk::Pomodoro::Phase::Idle) snprintf(sub, sizeof(sub), "Chưa bắt đầu · 25 phút tập trung");
    else snprintf(sub, sizeof(sub), "%s · vòng %d/%d%s", desk::pomodoroPhaseLabel(p.phase()), p.round(), p.rounds(),
                  p.paused() ? " · tạm dừng" : "");
    Text(UiSize::kSmall, sub, kPad, 152, kInk2);
    HLine(kPad, 172, W() - 2 * kPad, 3, kBlack);
    // The ring: one dot a minute of 25 (or the phase), filled for what is left.
    constexpr int kDots = 25;
    const int size = 520, top = 196;
    ring_area_ = {(W() - size) / 2, top, size, size};
    const uint32_t len = std::max<uint32_t>(1, p.phaseLengthSec());
    const uint32_t left = p.phase() == desk::Pomodoro::Phase::Idle ? len : p.remainingSec(now);
    const int filled = static_cast<int>((static_cast<uint64_t>(left) * kDots + len - 1) / len);
    const float cx = ring_area_.x + size / 2.0f, cy = top + size / 2.0f, rad = size / 2.0f - 24;
    for (int i = 0; i < kDots; ++i) {
        const float a = (-90 + 360.0f * i / kDots) * 3.14159265f / 180;
        const int dx = static_cast<int>(cx + rad * std::cos(a)), dy = static_cast<int>(cy + rad * std::sin(a));
        if (i < filled) Disc(dx, dy, 14, kBlack);
        else Ring(dx, dy, 14, 3, kBlack);
    }
    const uint32_t minutes = p.phase() == desk::Pomodoro::Phase::Idle ? 25 : p.remainingMinutes(now);
    TextCenter(UiSize::kClock, std::to_string(minutes), static_cast<int>(cx), static_cast<int>(cy) + 60);
    TextCenter(UiSize::kLarge, "phút còn lại", static_cast<int>(cx), static_cast<int>(cy) + 116);
    if (p.running() && MetalioRtc_TimeValid()) {
        TextCenter(UiSize::kCaption, "xong lúc " + HourMinute(DeskService::Now() + p.remainingSec(now)),
                   static_cast<int>(cx), static_cast<int>(cy) + 156, kInk2);
    }
    // Rounds.
    int y = top + size + 20;
    const int rd = 26, rgap = 18, rw = p.rounds() * rd + (p.rounds() - 1) * rgap;
    for (int i = 0; i < p.rounds(); ++i) {
        const int x = (W() - rw) / 2 + i * (rd + rgap) + rd / 2;
        const bool done = i < p.round() - 1 || (i == p.round() - 1 && p.phase() != desk::Pomodoro::Phase::Focus &&
                                                p.phase() != desk::Pomodoro::Phase::Idle);
        if (done) Disc(x, y + rd / 2, rd / 2, kBlack);
        else Ring(x, y + rd / 2, rd / 2, 3, kBlack);
    }
    // Buttons.
    y += rd + 28;
    const int gap = 16, bw = (W() - 2 * kPad - 2 * gap) / 3, bh = 84;
    btn_main_ = {kPad, y, bw, bh};
    btn_skip_ = {kPad + bw + gap, y, bw, bh};
    btn_stop_ = {kPad + 2 * (bw + gap), y, bw, bh};
    const char* main = p.phase() == desk::Pomodoro::Phase::Idle ? "Bắt đầu" : (p.paused() ? "Tiếp tục" : "Tạm dừng");
    RoundFill(btn_main_, bh / 2, kBlack);
    TextMiddle(UiSize::kBodyBold, main, btn_main_, true, kWhite, kBlack);
    for (const auto& [r, label] : {std::pair<Rect, const char*>{btn_skip_, "Bỏ qua"}, {btn_stop_, "Dừng"}}) {
        RoundFrame(r, bh / 2, 3, kBlack);
        TextMiddle(UiSize::kBody, label, r, true);
    }
    char today[64];
    snprintf(today, sizeof(today), "Hôm nay: %d vòng · %u phút tập trung", p.focusRoundsToday(),
             static_cast<unsigned>(p.focusMinutesToday()));
    TextCenter(UiSize::kSmall, today, W() / 2, y + bh + 50, kInk2);
    DrawFooter();
}

// ---- Drawing and touch --------------------------------------------------------------

void DeskView::Draw(const Data& d) {
    metalio_panel_set_rotation(rotation_);
    metalio_panel_clear();
    if (Landscape()) {
        DrawLandscape(d);
    } else {
        switch (page_) {
        case Page::kMain: DrawMain(d); break;
        case Page::kMonth: DrawMonth(); break;
        case Page::kPc: DrawPc(); break;
        case Page::kPomodoro: DrawPomodoro(); break;
        case Page::kCount: break;
        }
    }
}

void DeskView::Show(const Data& d, int rotation) {
    rotation_ = rotation;
    Draw(d);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
    metalio_panel_set_rotation(0);
}

void DeskView::Tick(const Data& d) {
    Draw(d);
    if (Landscape() || page_ == Page::kMain) {
        // The clock and the status line; the hour gets a full update (no ghosts).
        const struct tm t = LocalNow();
        if (t.tm_min == 0) metalio_panel_refresh(METALIO_REFRESH_FULL);
        else metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, 0, std::max(clock_area_.Right(), W()), clock_area_.Bottom());
    } else if (page_ == Page::kPomodoro) {
        metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, 0, W(), btn_main_.y);
    }
    metalio_panel_set_rotation(0);
}

DeskView::Event DeskView::Touch(int x, int y, Gesture g, const Data& d) {
    if (Landscape()) return g == Gesture::kTap ? Event::kExit : Event::kNone;
    if (rotation_ == 2) {
        // Upside down: the touch panel still reads the right way up.
        x = kW - 1 - x;
        y = kH - 1 - y;
        if (g == Gesture::kSwipeLeft) g = Gesture::kSwipeRight;
        else if (g == Gesture::kSwipeRight || g == Gesture::kEdgeBack) g = Gesture::kSwipeLeft; // from the right edge as held
    } else if (g == Gesture::kEdgeBack) {
        return Event::kExit; // back from any page, as on the other screens (the month, the PC, Pomodoro)
    }
    if (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight) {
        const int n = static_cast<int>(Page::kCount);
        page_ = static_cast<Page>((static_cast<int>(page_) + (g == Gesture::kSwipeLeft ? 1 : n - 1)) % n);
        if (page_ != Page::kMonth) month_offset_ = 0;
        Show(d, rotation_);
        return Event::kChanged;
    }
    if (g != Gesture::kTap) return Event::kNone;
    switch (page_) {
    case Page::kMain:
        return Event::kExit;
    case Page::kMonth:
        if (prev_month_.Hit(x, y, 12) || next_month_.Hit(x, y, 12)) {
            month_offset_ += next_month_.Hit(x, y, 12) ? 1 : -1;
            Show(d, rotation_);
            return Event::kChanged;
        }
        return Event::kNone;
    case Page::kPomodoro: {
        desk::Pomodoro& p = DeskService::Get().Pomodoro();
        const uint32_t now = DeskService::Seconds();
        if (btn_main_.Hit(x, y, 8)) p.toggle(now);
        else if (btn_skip_.Hit(x, y, 8)) p.skip(now);
        else if (btn_stop_.Hit(x, y, 8)) p.reset();
        else return Event::kNone;
        Draw(d);
        metalio_panel_refresh(METALIO_REFRESH_GRAY);
        metalio_panel_set_rotation(0);
        return Event::kChanged;
    }
    default:
        return Event::kNone;
    }
}
