#pragma once

// The Pokémon feature as one piece of the app (Thêm › Pokémon): which screen
// is up, what a touch does, what is saved. The device (app_main.cc) and the
// simulator (tools/sim) both run this same class; each gives it a Host for
// the two things that are theirs: leaving to the Thêm tab, and typing text.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "PokemonService.h"
#include "gesture.h"
#include "pokemon_battle.h"
#include "pokemon_view.h"

class PokemonApp {
public:
    class Host {
    public:
        virtual ~Host() = default;
        /** Back to the Thêm tab. */
        virtual void PokemonExit() = 0;
        /**
         * Open the keyboard on `initial`; call `done(true, text)` on Lưu or
         * `done(false, "")` on Huỷ. The keyboard owns the screen until then.
         */
        virtual void PokemonType(const std::string& title, const std::string& hint, const std::string& initial,
                                 std::function<void(bool save, const std::string& text)> done) = 0;
        /** Wait `ms` between the frames of a move's effect (the device sleeps; a script need not). */
        virtual void PokemonWait(int ms) { (void)ms; }
    };

    explicit PokemonApp(Host& host) : host_(host) {}

    /** Enter from Thêm: the first-companion choice when there is no save, else the main screen. */
    void Open();
    /**
     * Left without its own Back (a long press on Home, USB): optional, nothing is lost without it. Every action is
     * saved as it happens; a battle left mid-way keeps its encounter/trainer queued (HP/PP as they were) and the next
     * Open() starts over. This only frees the battle and forgets the screen, so a stray Redraw() cannot draw a game
     * screen over another mode.
     */
    void Close();
    /** Draw the current screen again (after standby, after the keyboard). */
    void Redraw();
    /** A touch: taps, and swipes on lists. */
    void Touch(int x, int y, Gesture g);
    /** Back button / BOOT: one step up, or out to Thêm. */
    void Back();

    // The feature's own settings, kept on the card (/.inkdesk/pokemon/settings.cfg).
    struct Prefs {
        bool home = false;    // the companion on the Hôm nay tab (in place of the word card)
        bool effects = true;  // move effects in battles
        int box_order = 0;    // the PC box's order: 0 catch date, 1 Pokédex number, 2 name (pokemon::PcOrder)
    };
    static Prefs LoadPrefs();
    static bool SavePrefs(const Prefs& p); // false: the card could not be written

    // What the Hôm nay tab shows of the game (show false: nothing).
    struct HomeInfo {
        bool show = false;
        uint16_t species = 0;
        std::string name;
        int level = 0, hp = 0, max_hp = 0;
        std::string notice; // "" or what waits ("Pokémon hoang dã!")
    };
    static HomeInfo Home(bool sd_ok);

    /** For tests (the simulator's monkey): which screen is up, and whether a battle is on. */
    int ScreenIndex() const { return static_cast<int>(screen_); }
    bool InBattle() const { return battle_ != nullptr; }

    /** The row's note in Thêm: the companion's level, or an invitation. */
    static std::string ExploreNote(bool sd_ok);
    /** Something is waiting (an encounter, a trainer, an item, an evolution): a mark on the Thêm row. */
    static bool HasNotice();

private:
    enum class Screen {
        Choose, Gender, Nick,            // the first companion
        Hub,                             // the main screen
        Party, Summary, Box,             // Pokémon
        Moveset, MovePick,               // a Pokémon's four moves: relearn or forget
        ReleaseAsk, EvolveAsk,           // confirming a release or an evolution from the summary
        Dex, DexDetail,
        Bag, ItemTarget, ItemSlot,
        Gyms, GymAsk,
        Event, MoveLearn, Message,       // reading events
        Card, Hof, Reset1, Reset2,       // trainer card, Hall of Fame, resetting the save
        Settings, ImportAsk,             // settings, replacing the save with a file from the card
        Battle, BattleEnd,
        PartyMove,                       // a new place in the party for the Pokémon in the summary
        SaveError,                       // the save cannot be read: leave, or install pokemon-save.bin over it
    };
    // Target: who gets the medicine; Slot: which of its moves an Ether fills.
    enum class BattleMenu { Main, Moves, Balls, Switch, Bag, Target, Slot };

    // ---- Screens ----
    void ShowChoose(); // the first companion, offering a save from the card when one waits there
    void ShowNext();   // after an event or a battle: the items received, the next event, or the main screen
    void ShowPartyMove();
    void AskImport(bool from_choose); // replace (or, before any starter, receive) the save from the card's file
    void BattleMedicine(int target); // the battle bag's medicine for party member `target` (asks the move for an Ether)
    void ShowHub();
    void ShowParty();
    void ShowSummary();
    void ShowBox();
    void ShowDex();
    void ShowDexDetail(uint16_t species);
    void ShowBag();
    void ShowItemTarget();
    void ShowItemSlot();
    void ShowGyms();
    void ShowEvent();
    void ShowMoveLearn();
    void Show(const std::string& title, const std::string& text, Screen next); // a message, then `next`
    void AfterMessage(); // the message is closed: on to `message_next_`
    void ClearReceived(); // the items notice was seen: clear the list (remembered when the card would not take it)
    void ShowBattle(bool full = false);
    void ShowBattleEnd();
    void ShowNotice();
    void ShowCard();
    void ShowSettings();
    void PlayEffects();
    void ShowMoveset();
    void ShowMovePick();
    std::vector<uint8_t> Learnable(const pokemon::PokemonRecord& r) const;
    void ShowHof();

    // ---- Actions ----
    bool Refresh();
    void StartedBattle();
    void BattleTouch(const PokemonView::Hit& hit);
    void AfterBattleAction();
    void ListTouch(const PokemonView::Hit& hit, Gesture g);
    void PageBy(int delta);
    void SummaryButton(int index);
    void UseItem(uint8_t item_id, uint32_t record_id, int slot);
    void CreateStarter(const std::string& nickname);
    void ResolveFrontEvent(int option);
    void LeaveBattle();

    // ---- Helpers ----
    uint16_t MaxHp(const pokemon::PokemonRecord& r) const;
    int CurrentHp(const pokemon::PokemonRecord& r) const;
    std::string NameOf(const pokemon::PokemonRecord& r) const;
    pokemon::BattleRecordEntry MovesOf(const pokemon::PokemonRecord& r) const;
    PokemonView::Summary SummaryOf(const pokemon::PokemonRecord& r, bool party) const;
    int OwnedCount(uint8_t item_id) const;
    std::vector<uint8_t> OwnedItems() const;
    PokemonView::Battle BattleScreen() const;
    std::string BannerText() const;
    int Pages(int rows) const { return rows <= 0 ? 1 : (rows + PokemonView::kRowsPerPage - 1) / PokemonView::kRowsPerPage; }

    Host& host_;
    PokemonView view_;
    Screen screen_ = Screen::Hub;
    bool closed_ = false;                  // Close() since the last Open(): Redraw/Touch/Back do nothing
    pokemon::PokemonSnapshot snap_{};

    // The first companion
    int starter_sel_ = -1;
    uint16_t species_ = 1;
    pokemon::Gender gender_ = pokemon::Gender::Male;

    // Lists and what is picked in them
    int page_ = 0;
    pokemon::PokemonRecord picked_{};      // the Pokémon in the Summary
    bool picked_in_party_ = true;
    Screen summary_from_ = Screen::Party;
    uint8_t item_ = 0;                     // the item being used
    std::string message_next_text_;
    Screen message_next_ = Screen::Hub;
    uint8_t gym_ = 0;                      // the gym asked about
    std::vector<pokemon::PokemonRecord> box_page_;
    uint32_t box_total_ = 0;
    uint16_t dex_species_ = 0;
    int moveset_slot_ = 0;                 // the move slot being changed
    std::vector<uint8_t> pick_moves_;      // the moves offered to relearn
    int pick_page_ = 0;                    // their page, when they need more rows than fit

    // A battle
    std::unique_ptr<PokemonBattle> battle_;
    BattleMenu bmenu_ = BattleMenu::Main;
    std::vector<uint8_t> bag_items_;       // the items listed in the bag / offered in a battle
    int battle_bag_page_ = 0;              // the page of the battle bag, when its items need more buttons than fit
    bool clear_received_ = false;          // the message on screen lists items to clear on OK
    bool received_unclearable_ = false;    // clearing that list failed since Open(): it is not shown again
    uint8_t battle_item_ = 0;              // the medicine being used in a battle
    int battle_target_ = 0;                // the party member it goes to
    bool import_from_choose_ = false;      // the save import was asked from the first-companion (or save error) screen
    bool error_offers_import_ = false;     // the save error screen shows "Nhập save" (a file waits on the card)
    Prefs prefs_{};
};
