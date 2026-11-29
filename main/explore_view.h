#pragma once

// "Thêm" tab (more, design A+): the apps: the file manager, transferring
// files over Wi-Fi or USB, online libraries (OPDS), KOReader sync, reading
// statistics, Desk, Pokémon, the Game Boy emulator and the Lua apps on the
// card (Ứng dụng); later the dictionary, a translator and others.
// Shown as a grid of icons (3 a row) or as a list, one large row each with
// its note; the button at the top right switches, and the choice is kept.
//
// Arranging: hold an app (0.6 s) and it is picked (drawn inverted); a tap on
// another place moves it there, the ones between shift. "Ẩn" / "Hiện" hides
// the picked app from the tab (hidden ones are shown grayed while arranging),
// "Mặc định" puts the order back and shows all, "Xong" or BOOT ends. The
// order and the hidden set are kept in NVS; an app added by a later firmware
// goes at the end.

#include <cstdint>
#include <string>
#include <vector>

#include "ui.h"

class ExploreView {
public:
    // The numbers are saved in NVS (the order): never renumber, add at the end.
    enum class Item { kNone, kFiles, kOpds, kSend, kUsb, kSync, kStats, kDesk, kPokemon, kGameBoy, kRecorder, kApps, kAssistant,
                      kSwitchView };
    enum class Arrange { kNone, kDone };
    struct Entry; // an app's icon, names and note (explore_view.cc)

    /** Notes under the rows that change (sync account, today's reading, the Pokémon companion). Ends arranging. */
    void Show(const std::string& sync_note, const std::string& stats_note, const std::string& pokemon_note);
    Item Hit(int x, int y) const;
    /** Grid to list or back (saved); the caller shows the tab again. */
    void SwitchView();

    bool Arranging() const { return arranging_; }
    /** Arranging, `picked` chosen; draws the tab in its arranging form. */
    void StartArrange(Item picked);
    /** A tap while arranging: picks, moves, hides or shows (drawn again); kDone: "Xong". */
    Arrange ArrangeTouch(int x, int y);

private:
    bool Grid() const;
    void Load() const;
    void Save() const;
    bool Hidden(Item it) const;
    void Draw(bool full);

    std::vector<std::pair<ui::Rect, Item>> rows_;
    mutable int grid_ = -1; // -1: not read yet
    mutable bool loaded_ = false;
    mutable std::vector<Item> order_;
    mutable uint32_t hidden_ = 0; // bit per Item
    std::string notes_[3];        // sync, stats, Pokémon
    bool arranging_ = false;
    Item picked_ = Item::kNone;
    ui::Rect done_, hide_, reset_;
};
