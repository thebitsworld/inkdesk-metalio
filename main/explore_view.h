#pragma once

// "Thêm" tab (more, design A+): the apps, one large row each: the file
// manager, transferring files over Wi-Fi or USB, online libraries (OPDS),
// KOReader sync, reading statistics and Desk; later the dictionary, a
// translator and others.

#include <string>
#include <vector>

#include "ui.h"

class ExploreView {
public:
    enum class Item { kNone, kFiles, kOpds, kSend, kUsb, kSync, kStats, kDesk };

    /** Notes under the rows that change (sync account, today's reading). */
    void Show(const std::string& sync_note, const std::string& stats_note);
    Item Hit(int x, int y) const;

private:
    std::vector<std::pair<ui::Rect, Item>> rows_;
};
