#pragma once

// Desk (design A+, after the owner's X4 Pro): four pages swiped sideways,
// a dot for each at the bottom.
//   Main: big clock, solar and lunar date with can chi, the next lunar or
//     public holiday, a weather card (rain in the next hours, air quality,
//     every 3 hours), the book being read and today's tasks, a PC strip.
//   Month: lunar days under each date, today filled; can chi and giờ
//     hoàng đạo of today, the next milestones. ‹ › change the month.
//   PC: CPU and RAM gauges, disk, network, uptime, Claude usage, from
//     desk_agent.py on the PC.
//   Pomodoro: a ring of 25 dots, minutes left, start/pause, skip, stop.
// Stood sideways (accelerometer) the main page is drawn landscape. Also
// the face while resting (Settings › Desk › Hiện Desk khi nghỉ).

#include <cstdint>
#include <string>
#include <vector>

#include "gesture.h"
#include "home_view.h"
#include "ui.h"

class DeskView {
public:
    enum class Page { kMain, kMonth, kPc, kPomodoro, kCount };
    struct Data {
        std::string book_title;
        int progress = -1; // per mille
        uint32_t today_sec = 0, goal_sec = 0;
        std::vector<HomeView::TaskLine> tasks;
        std::string note; // a line at the bottom ("Đang lấy thời tiết…", an error)
    };
    enum class Event { kNone, kExit, kChanged };

    /** Draw the page (rotation 0 portrait, 2 upside down; 1 or 3 landscape: the main page only). Full refresh. */
    void Show(const Data& d, int rotation);
    /** The minute changed: the clock (main) or the timer (Pomodoro) again, a quick refresh. */
    void Tick(const Data& d);
    Event Touch(int x, int y, Gesture g, const Data& d);
    Page CurrentPage() const { return page_; }
    void SetPage(Page p) { page_ = p; }
    int Rotation() const { return rotation_; }
    bool Landscape() const { return rotation_ == 1 || rotation_ == 3; }

private:
    void Draw(const Data& d);
    void DrawMain(const Data& d);
    void DrawLandscape(const Data& d);
    void DrawMonth();
    void DrawPc();
    void DrawPomodoro();
    void DrawFooter();
    int DrawClockBlock(int x, int y, int w, bool big); // centred in w; returns the bottom
    void DrawWeatherCard(const ui::Rect& r, bool compact);
    void DrawPcStrip(int x, int y, int w);
    void DrawBookAndTasks(const ui::Rect& r, const Data& d);

    Page page_ = Page::kMain;
    int rotation_ = 0;
    int month_offset_ = 0; // months from now on the month page
    ui::Rect clock_area_, ring_area_, prev_month_, next_month_;
    ui::Rect btn_main_, btn_skip_, btn_stop_;
};
