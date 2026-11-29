#pragma once

// Pieces the assistant's screens share: text broken into the lines of
// pages (the e-ink screen does not scroll), and touches read straight from
// the panel while a screen owns the loop (as "Ghi âm" does): a tap, a swipe,
// a held finger, or one of the touch keys under the display.

#include <cstdint>
#include <string>
#include <vector>

#include "metalio_touch.h"
#include "ui.h"

namespace aiui {

/** A QR code of `text` filling a `size` square at x, y (white quiet zone); false if it does not encode. */
bool DrawQr(const std::string& text, int x, int y, int size);

/** `text` broken into lines `w` px wide; paragraphs ('\n') kept, an empty line between them. */
std::vector<std::string> Lines(UiSize size, const std::string& text, int w);

struct Touch {
    enum class Kind { kNone, kTap, kSwipeLeft, kSwipeRight, kSwipeDown, kKeyLeft, kKeyMiddle, kKeyRight };
    Kind kind = Kind::kNone;
    int x = 0, y = 0; // where the finger went down
};

/** Poll the touch panel; a gesture is reported when the finger lifts. */
class TouchReader {
public:
    Touch Poll();
    bool Down() const { return down_; }
    /** Where the finger went down (while Down). */
    int StartX() const { return start_.start_x; }
    int StartY() const { return start_.start_y; }
    /** How long the finger has been down, µs. */
    int64_t HeldUs() const;
    /** Forget the touch in progress (it was used as a hold): its lift reports nothing. */
    void Consume() { consumed_ = true; }

private:
    bool down_ = false, consumed_ = false;
    int64_t down_at_ = 0;
    metalio_touch_point_t start_ = {}, last_ = {};
};

} // namespace aiui
