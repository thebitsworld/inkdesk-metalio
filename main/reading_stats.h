#pragma once

// Reading time per day (dpReader, DuoReader): kept on the card in
// <cache dir>/stats.txt, one line per day: YYYYMMDD, seconds, pages.
//
// Time counts while a book is open and the reader acts on it: each touch,
// key or page turn adds the time since the previous one, at most kMaxGap
// (a page read slowly still counts; the reader walking away does not).
// Days need the clock (Ngày giờ); without it nothing is counted.

#include <cstdint>
#include <string>
#include <vector>

class ReadingStats {
public:
    struct Day {
        uint32_t date = 0;    // YYYYMMDD (local time)
        uint32_t seconds = 0;
        uint32_t pages = 0;
    };

    static constexpr int64_t kMaxGap = 3 * 60; // seconds

    void Load();
    /** Write the days if anything changed since the last save. */
    void Save();

    /** The reader did something in a book at `now_us` (esp_timer microseconds). */
    void Active(int64_t now_us);
    /** A page turned in a book. */
    void PageTurned();
    /** Reading stopped (book closed, standby): the next Active starts afresh. */
    void Pause();

    /** Today's numbers (zero when the clock is not set). */
    Day Today() const;
    /** The day `days_ago` days before today (0 = today). */
    Day DayBefore(int days_ago) const;
    /** Days in a row, up to today (or yesterday if today has none yet), with at least `min_seconds`. */
    int Streak(uint32_t min_seconds) const;
    /** Seconds read in the current month. */
    uint32_t MonthSeconds() const;
    /** Days with any reading. */
    int ActiveDays() const;

    /** "25 phút", "1 giờ 05 phút". */
    static std::string Minutes(uint32_t seconds);

private:
    static uint32_t DateOf(int days_ago); // 0 if the clock is not set
    Day* TodayEntry();

    std::vector<Day> days_; // by date
    int64_t last_us_ = 0;
    bool dirty_ = false;
    int64_t saved_us_ = 0;
};
