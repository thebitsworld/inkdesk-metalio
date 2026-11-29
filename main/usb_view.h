#pragma once

// "Copy books over USB": the SD card is a drive on the PC until the user
// touches Done (or presses BOOT).

#include <string>

#include "text_page.h"

class UsbView {
public:
    UsbView();

    /** Export the card and draw the screen; false if the card is unusable. */
    bool Start();
    /** Redraw when the PC connection state changes; call from the main loop. */
    void Poll();
    /** Take the card back; false if it is still exported to the PC (try again). */
    bool Stop();

    bool HitDone(int x, int y) const;

private:
    void Draw(bool started);

    TextPage ui_;
    bool host_shown_ = false;
    std::string status_;
};
