#include "reading_stats.h"

#include "txt_book.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <esp_log.h>

#define TAG "Stats"

namespace {

constexpr const char* kHeader = "inkdesk-stats 1";
constexpr size_t kKeepDays = 800;
constexpr int64_t kSaveEveryUs = 5LL * 60 * 1000 * 1000; // also saved on Pause

std::string FilePath() { return std::string(BookCacheDir()) + "/stats.txt"; }

bool ClockSet() { return time(nullptr) > 1735689600; } // after 2025-01-01

} // namespace

uint32_t ReadingStats::DateOf(int days_ago) {
    if (!ClockSet()) return 0;
    const time_t t = time(nullptr) - static_cast<time_t>(days_ago) * 24 * 3600;
    struct tm local = {};
    localtime_r(&t, &local);
    return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
}

void ReadingStats::Load() {
    days_.clear();
    FILE* f = fopen(FilePath().c_str(), "rb");
    if (f == nullptr) return;
    char line[96];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        if (first) {
            first = false;
            if (std::string(line).rfind(kHeader, 0) != 0) break;
            continue;
        }
        Day d;
        char* p = line;
        d.date = static_cast<uint32_t>(strtoul(p, &p, 10));
        d.seconds = static_cast<uint32_t>(strtoul(p, &p, 10));
        d.pages = static_cast<uint32_t>(strtoul(p, &p, 10));
        if (d.date >= 20000101 && d.date <= 21001231) days_.push_back(d);
    }
    fclose(f);
    std::sort(days_.begin(), days_.end(), [](const Day& a, const Day& b) { return a.date < b.date; });
    ESP_LOGI(TAG, "%u day(s) of reading", static_cast<unsigned>(days_.size()));
}

void ReadingStats::Save() {
    if (!dirty_) return;
    if (days_.size() > kKeepDays) days_.erase(days_.begin(), days_.end() - kKeepDays);
    const std::string path = FilePath(), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return;
    bool ok = fprintf(f, "%s\n", kHeader) > 0;
    for (const Day& d : days_) {
        ok = ok && fprintf(f, "%u\t%u\t%u\n", static_cast<unsigned>(d.date), static_cast<unsigned>(d.seconds),
                           static_cast<unsigned>(d.pages)) > 0;
    }
    ok = fclose(f) == 0 && ok;
    remove(path.c_str());
    if (ok && rename(tmp.c_str(), path.c_str()) == 0) {
        dirty_ = false;
    } else {
        ESP_LOGW(TAG, "%s: not saved", path.c_str());
    }
}

ReadingStats::Day* ReadingStats::TodayEntry() {
    const uint32_t today = DateOf(0);
    if (today == 0) return nullptr;
    auto it = std::lower_bound(days_.begin(), days_.end(), today, [](const Day& d, uint32_t v) { return d.date < v; });
    if (it == days_.end() || it->date != today) {
        Day d;
        d.date = today;
        it = days_.insert(it, d);
    }
    return &*it;
}

void ReadingStats::Active(int64_t now_us) {
    if (last_us_ > 0 && now_us > last_us_) {
        const int64_t gap = std::min<int64_t>((now_us - last_us_) / 1000000, kMaxGap);
        if (gap > 0) {
            if (Day* d = TodayEntry()) {
                d->seconds += static_cast<uint32_t>(gap);
                dirty_ = true;
            }
        }
    }
    last_us_ = now_us;
    if (dirty_ && now_us - saved_us_ > kSaveEveryUs) {
        saved_us_ = now_us;
        Save();
    }
}

void ReadingStats::PageTurned() {
    if (Day* d = TodayEntry()) {
        ++d->pages;
        dirty_ = true;
    }
}

void ReadingStats::Pause() {
    last_us_ = 0;
    Save();
}

ReadingStats::Day ReadingStats::DayBefore(int days_ago) const {
    const uint32_t date = DateOf(days_ago);
    for (const Day& d : days_) {
        if (d.date == date) return d;
    }
    Day empty;
    empty.date = date;
    return empty;
}

ReadingStats::Day ReadingStats::Today() const { return DayBefore(0); }

int ReadingStats::Streak(uint32_t min_seconds) const {
    if (min_seconds == 0) min_seconds = 60;
    int streak = 0;
    // Today may still be short of the goal: then count from yesterday.
    int start = Today().seconds >= min_seconds ? 0 : 1;
    for (int i = start; i < 800; ++i) {
        const Day d = DayBefore(i);
        if (d.date == 0 || d.seconds < min_seconds) break;
        ++streak;
    }
    return streak;
}

uint32_t ReadingStats::MonthSeconds() const {
    const uint32_t month = DateOf(0) / 100;
    uint32_t total = 0;
    for (const Day& d : days_) {
        if (d.date / 100 == month) total += d.seconds;
    }
    return total;
}

int ReadingStats::ActiveDays() const {
    return static_cast<int>(std::count_if(days_.begin(), days_.end(), [](const Day& d) { return d.seconds >= 60; }));
}

std::string ReadingStats::Minutes(uint32_t seconds) {
    const unsigned minutes = seconds / 60;
    char text[32];
    if (minutes < 60) snprintf(text, sizeof(text), "%u phút", minutes);
    else snprintf(text, sizeof(text), "%u giờ %02u phút", minutes / 60, minutes % 60);
    return text;
}
