#pragma once

// "Pokémon" (Thêm › Pokémon): every screen of the feature, drawn with the
// interface kit and the game's 1-bit pictures from the card (pokemon_art.h;
// without them a numbered badge stands in for each picture). This file only
// draws and hit-tests; PokemonApp decides what a touch does.

#include <cstdint>
#include <string>
#include <vector>

#include "PokemonSpecies.h"
#include "PokemonTypes.h"
#include "ui.h"

class PokemonView {
public:
    /** The first companions, in the order they are shown (the game's own four). */
    static constexpr int kStarterCount = 4;
    static constexpr uint16_t kStarters[kStarterCount] = {1, 4, 7, 25}; // Bulbasaur, Charmander, Squirtle, Pikachu

    enum class Kind { kNone, kBack, kCard, kConfirm, kOption, kRow };
    struct Hit {
        Kind kind = Kind::kNone;
        int index = -1; // kCard: 0..3; kOption: button; kRow: row on the page
    };

    // ---- Choosing the first companion ----
    /**
     * Step 1: four cards, `selected` (0..3, -1 none) framed; `full` for a clean refresh. `import_offer`:
     * a save file waits on the card, and a "Nhận save" link (kOption 0) is shown.
     */
    void ShowChoose(int selected, bool full = true, bool import_offer = false);
    /** Step 2: Đực / Cái (options 0 / 1) for `species`. */
    void ShowGender(uint16_t species);
    /** Step 3: "Đặt biệt danh" / "Dùng tên loài" (options 0 / 1). */
    void ShowNickAsk(uint16_t species, pokemon::Gender gender);

    // ---- The main screen ----
    struct Hub {
        pokemon::PokemonRecord leader;
        uint16_t hp = 0, max_hp = 0;
        uint32_t lifetime_minutes = 0;
        std::string banner; // "" when nothing waits; else what does ("Có Pokémon hoang dã!")
        int badges = 0;     // gym badges won, 0..8
        std::vector<std::string> menu; // rows, hit as kRow 0..n-1
    };
    /** Banner = kConfirm, the companion = kCard 0, menu = kRow. */
    void ShowHub(const Hub& h);

    // ---- A list (party, Pokédex, bag, box, gyms ...) ----
    struct ListRow {
        std::string title, note, value;
        uint16_t species = 0; // picture at the left; 0: none
        int bar = -1;         // permille, a bar under the note; -1: none
        bool dim = false;     // gray (not owned, locked)
        bool mark = false;    // a check mark (caught, defeated)
    };
    /** `page` of `pages`; `hint` under the page dots. Rows are kRow 0..n-1; swipes page, the owner handles them. */
    void ShowList(const std::string& title, const std::vector<ListRow>& rows, int page, int pages,
                  const std::string& hint = {});
    static constexpr int kRowsPerPage = 8;

    // ---- A Pokémon's summary ----
    struct Summary {
        pokemon::PokemonRecord record;
        uint16_t hp = 0, max_hp = 0;
        std::string status;
        uint16_t stats[5] = {}; // HP, attack, defense, special, speed
        uint8_t iv[5] = {};     // the same order
        struct Move {
            std::string name, type;
            int pp = 0, max_pp = 0;
        };
        std::vector<Move> moves;
        std::vector<std::string> notes; // short lines under the moves (where it was met, how it evolves)
        std::vector<std::string> buttons; // kOption 0..n-1
        bool leader = false;
    };
    void ShowSummary(const Summary& s);

    // ---- A message with a picture and buttons (events, results, Pokédex entries) ----
    /** `art_file` (a trainer's portrait, say) is drawn instead of the species' picture when given. */
    void ShowPrompt(const std::string& title, uint16_t species, const std::string& heading, const std::string& text,
                    const std::vector<std::string>& buttons, bool back = true, const std::string& art_file = {});

    // ---- The trainer card: badges, reading time, the Pokédex ----
    struct Card {
        pokemon::PokemonRecord leader;
        uint32_t lifetime_minutes = 0;
        uint16_t progress = 0;  // PokemonState::battleProgress: bits 0-7 gyms, 8-11 Elite Four, 12 Champion
        unsigned seen = 0, caught = 0, owned = 0;
        std::vector<std::string> buttons; // kOption 0..n-1
    };
    void ShowCard(const Card& c);

    // ---- A battle ----
    struct Fighter {
        uint16_t species = 0;
        std::string name, status;
        int level = 0, hp = 0, max_hp = 0;
        pokemon::Gender gender = pokemon::Gender::Unknown;
        bool shiny = false;
    };
    struct BattleButton {
        std::string label, sub;
        bool enabled = true;
    };
    struct Battle {
        Fighter opponent, player;
        std::string log;       // lines separated by '\n'
        std::string menu_title; // "" none; else a caption over the buttons ("Chọn chiêu")
        std::vector<BattleButton> buttons; // two columns, kOption 0..n-1
        bool back_button = false; // a "‹ Quay lại" strip under the buttons: kConfirm
    };
    void ShowBattle(const Battle& b, bool full = false);
    /**
     * One frame of a move's effect over the battle on screen: the picture of
     * one side redrawn (or left out: a blink) with `overlay` (an effect frame,
     * "" none) over it, refreshed fast in that box only.
     */
    void BattleArtFrame(bool opponent_side, uint16_t species, const std::string& overlay, bool hidden);

    /** A note over the screen (nothing could be saved). */
    void ShowError(const std::string& text);

    Hit HitTest(int x, int y) const;

    /** Vietnamese name of a type ("Cỏ"); "" for None. */
    static const char* TypeName(pokemon::PokemonType t);
    static const char* GenderName(pokemon::Gender g);

private:
    ui::Rect cards_[kStarterCount];
    ui::Rect confirm_;
    ui::Rect options_[8];
    int option_count_ = 0;
    std::vector<ui::Rect> rows_;
    bool has_cards_ = false, has_back_ = true;
    ui::Rect companion_;
};
