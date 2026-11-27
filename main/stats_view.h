#pragma once

// Reading stats screen (from the library's "Thống kê"): today's time and the
// daily goal (touch the goal row to change it), the streak of days at the
// goal, the last 7 days as bars, this month's time and the days read.
// Touch the header or press BOOT to go back.

#include "reading_stats.h"
#include "text_page.h"

class StatsView {
public:
    StatsView();

    void Show(const ReadingStats& stats);
    bool HitBack(int x, int y) const;
    /** The goal row: the caller cycles the goal and shows the screen again. */
    bool HitGoal(int x, int y) const;

private:
    TextPage ui_;
    TextPage big_;
};
