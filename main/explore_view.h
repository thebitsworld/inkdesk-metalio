#pragma once

// "Thêm" tab (more, design A+): the apps: the file manager, transferring
// files over Wi-Fi or USB, online libraries (OPDS), KOReader sync, reading
// statistics, Desk, Pokémon, the Game Boy emulator and the Lua apps on the
// card (Ứng dụng); later the dictionary, a translator and others.
// Shown as a grid of icons (3 a row) or as a list, one large row each with
// its note; the button at the top right switches, and the choice is kept.

#include <string>
#include <vector>

#include "ui.h"

class ExploreView {
public:
    enum class Item { kNone, kFiles, kOpds, kSend, kUsb, kSync, kStats, kDesk, kPokemon, kGameBoy, kRecorder, kApps, kAssistant,
                      kSwitchView };

    /** Notes under the rows that change (sync account, today's reading, the Pokémon companion). */
    void Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note);
    Item Hit(int x, int y) const;
    /** Grid to list or back (saved); the caller shows the tab again. */
    void SwitchView();

private:
    bool Grid() const;
    std::vector<std::pair<ui::Rect, Item>> rows_;
    mutable int grid_ = -1; // -1: not read yet
};
