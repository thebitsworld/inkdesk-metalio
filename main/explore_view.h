#pragma once

// "Thêm" tab (more, design A+): the apps, one large row each: the file
// manager, transferring files over Wi-Fi or USB, online libraries (OPDS),
// KOReader sync, reading statistics, Desk, Pokémon, the Game Boy emulator and the Lua apps on the
// card (Ứng dụng); later the dictionary, a translator and others.

#include <string>
#include <vector>

#include "ui.h"

class ExploreView {
public:
    enum class Item { kNone, kFiles, kOpds, kSend, kUsb, kSync, kStats, kDesk, kPokemon, kGameBoy, kRecorder, kApps, kAssistant };

    /** Notes under the rows that change (sync account, today's reading, the Pokémon companion). */
    void Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note);
    Item Hit(int x, int y) const;

private:
    std::vector<std::pair<ui::Rect, Item>> rows_;
};
