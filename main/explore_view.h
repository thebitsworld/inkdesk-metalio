#pragma once

// Explore tab (design A+): where books and data come from and go to, one
// large row each: online libraries (OPDS), sending books over Wi-Fi, the
// card as a USB drive, KOReader sync, reading statistics and Desk.

#include <string>
#include <vector>

#include "ui.h"

class ExploreView {
public:
    enum class Item { kNone, kOpds, kSend, kUsb, kSync, kStats, kDesk };

    /** Notes under the rows that change (sync account, today's reading). */
    void Show(const std::string& sync_note, const std::string& stats_note);
    Item Hit(int x, int y) const;

private:
    std::vector<std::pair<ui::Rect, Item>> rows_;
};
