#include "stats_view.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"
#include "settings.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace {

constexpr int kW = METALIO_LOGICAL_W;
constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kHeaderBottom = 114;
constexpr int kTodayBase = 230;     // "Hôm nay" and the big number
constexpr int kGoalBarY = 300;      // progress to the goal
constexpr int kGoalRowTop = 340;    // "Mục tiêu mỗi ngày  [30 phút]"
constexpr int kGoalRowH = 90;
constexpr int kChartTop = 620, kChartH = 250; // bars of the last 7 days
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
constexpr const char* kWeekdays[] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};

void Frame(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 2, gray);
    metalio_panel_fill_rect(x, y + h - 2, w, 2, gray);
    metalio_panel_fill_rect(x, y, 2, h, gray);
    metalio_panel_fill_rect(x + w - 2, y, 2, h, gray);
}

int WeekdayOf(uint32_t date) {
    struct tm t = {};
    t.tm_year = static_cast<int>(date / 10000) - 1900;
    t.tm_mon = static_cast<int>(date / 100 % 100) - 1;
    t.tm_mday = static_cast<int>(date % 100);
    t.tm_hour = 12;
    mktime(&t);
    return t.tm_wday;
}

} // namespace

StatsView::StatsView() : ui_(UiFont()), big_(ReaderFonts(1, 20).heading) {}

void StatsView::Show(const ReadingStats& stats) {
    metalio_panel_clear();
    ui_.DrawLine("‹ Thống kê đọc", kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);

    const ReadingStats::Day today = stats.Today();
    if (today.date == 0) {
        ui_.DrawLine("Chưa đặt ngày giờ.", kMarginX, kTodayBase);
        ui_.DrawLine("Đặt ở Cài đặt › Ngày giờ để thống kê", kMarginX, kTodayBase + 56);
        ui_.DrawLine("thời gian đọc theo từng ngày.", kMarginX, kTodayBase + 104);
        metalio_panel_refresh(METALIO_REFRESH_FULL);
        return;
    }

    const Settings& cfg = Settings::Get();
    const uint32_t goal = static_cast<uint32_t>(cfg.DailyGoalSeconds());
    ui_.DrawLine("Hôm nay", kMarginX, kTodayBase);
    const std::string minutes = ReadingStats::Minutes(today.seconds);
    big_.DrawLine(minutes.c_str(), kW - kMarginX - big_.MeasureLine(minutes.c_str()), kTodayBase);
    // Progress to the goal (or a plain line without one).
    constexpr int kBarW = kW - 2 * kMarginX;
    metalio_panel_fill_rect(kMarginX, kGoalBarY - 3, kBarW, 6, 12);
    if (goal > 0) {
        const int done = static_cast<int>(std::min<uint32_t>(today.seconds, goal) * kBarW / goal);
        metalio_panel_fill_rect(kMarginX, kGoalBarY - 5, done, 10, 0);
    }

    ui_.DrawLine("Mục tiêu mỗi ngày", kMarginX, kGoalRowTop + kGoalRowH / 2 + ui_.Ascender() / 2);
    const char* goal_text = cfg.ValueText(Setting::kDailyGoal);
    const int gw = ui_.MeasureLine(goal_text);
    Frame(kW - kMarginX - gw - 24, kGoalRowTop + 18, gw + 24, kGoalRowH - 36, 6);
    ui_.DrawLine(goal_text, kW - kMarginX - gw - 12, kGoalRowTop + kGoalRowH / 2 + ui_.Ascender() / 2);
    metalio_panel_fill_rect(kMarginX, kGoalRowTop + kGoalRowH, kBarW, 1, 10);

    char line[64];
    const int streak = stats.Streak(goal);
    if (goal > 0) snprintf(line, sizeof(line), "Đạt mục tiêu %d ngày liền", streak);
    else snprintf(line, sizeof(line), "Đọc %d ngày liền", streak);
    ui_.DrawLine(line, kMarginX, kGoalRowTop + kGoalRowH + 64);

    // The last 7 days, oldest on the left; the goal as a dashed line.
    ui_.DrawLine("7 ngày qua", kMarginX, kChartTop - 40);
    ReadingStats::Day week[7];
    uint32_t top = std::max<uint32_t>(goal, 15 * 60);
    for (int i = 0; i < 7; ++i) {
        week[i] = stats.DayBefore(6 - i);
        top = std::max(top, week[i].seconds);
    }
    const int cell = kBarW / 7;
    const int base_y = kChartTop + kChartH;
    for (int i = 0; i < 7; ++i) {
        const int x = kMarginX + i * cell;
        const int h = static_cast<int>(static_cast<uint64_t>(week[i].seconds) * (kChartH - 40) / top);
        metalio_panel_fill_rect(x + 16, base_y - h, cell - 32, h, i == 6 ? 0 : 6);
        char m[16];
        snprintf(m, sizeof(m), "%u", static_cast<unsigned>(week[i].seconds / 60));
        if (week[i].seconds >= 60) ui_.DrawLine(m, x + (cell - ui_.MeasureLine(m)) / 2, base_y - h - 10);
        const char* wd = kWeekdays[WeekdayOf(week[i].date)];
        ui_.DrawLine(wd, x + (cell - ui_.MeasureLine(wd)) / 2, base_y + 44);
    }
    metalio_panel_fill_rect(kMarginX, base_y, kBarW, 2, 0);
    if (goal > 0) {
        const int gy = base_y - static_cast<int>(static_cast<uint64_t>(goal) * (kChartH - 40) / top);
        for (int x = kMarginX; x < kMarginX + kBarW; x += 16) metalio_panel_fill_rect(x, gy, 8, 2, 4);
    }
    ui_.DrawLine("(phút)", kW - kMarginX - ui_.MeasureLine("(phút)"), kChartTop - 40);

    int y = base_y + 120;
    snprintf(line, sizeof(line), "Tháng này: %s", ReadingStats::Minutes(stats.MonthSeconds()).c_str());
    ui_.DrawLine(line, kMarginX, y);
    snprintf(line, sizeof(line), "Số ngày có đọc: %d", stats.ActiveDays());
    ui_.DrawLine(line, kMarginX, y + 52);
    snprintf(line, sizeof(line), "Hôm nay lật %u trang", static_cast<unsigned>(today.pages));
    ui_.DrawLine(line, kMarginX, y + 104);

    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, kBarW, 1, 8);
    ui_.DrawLine("Chạm mục tiêu để đổi", kMarginX, kFooterBaseline);
    DrawBattery(ui_, kW - kMarginX - 180, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

bool StatsView::HitBack(int x, int y) const {
    (void)x;
    return y < kHeaderBottom + 8;
}

bool StatsView::HitGoal(int x, int y) const {
    (void)x;
    return y >= kGoalRowTop && y < kGoalRowTop + kGoalRowH;
}
