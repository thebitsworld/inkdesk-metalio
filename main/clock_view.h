#pragma once

// Setting the date and time by hand (the reader has no network time yet):
// day, month, year, hour and minute with − and + buttons, in Vietnam time
// (TZ ICT-7). "Lưu ›" sets the system clock and the RTC chip, "‹ Huỷ" or
// BOOT leaves it as it was.

#include <cstdint>

#include "text_page.h"

class ClockView {
public:
    ClockView();

    /** Start from the current time if the clock is set, else from the build date. */
    void Open();
    void Show();

    enum class Result { None, Save, Cancel };
    /** A touch: a − or + changes a field (redrawn at once), or the header. */
    Result Touch(int x, int y);
    /** The time shown, as seconds since 1970 UTC. */
    int64_t Epoch() const;

private:
    void Redraw(int row);
    void Clamp();

    TextPage ui_;
    int fields_[5] = {1, 1, 2027, 8, 0}; // day, month, year, hour, minute
};
