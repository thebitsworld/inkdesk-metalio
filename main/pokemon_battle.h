#pragma once

// One battle, without any drawing: wild Pokémon, a road trainer or a gym. A
// port of the flow in the game's PokemonActivity (set up the fighters, resolve
// a turn, pay out XP, catch, run, switch, move on to the next opponent), on
// the game's own engine (PokemonService::resolveBattleTurn and friends). The
// screens (pokemon_app.cc) read what is public here and call the actions.
//
// Left out on purpose, against the X4 Pro version: the opponent trainer's own
// item use and switching, gym "heal charges", move animations.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "PokemonService.h"
#include "PokemonTrainers.h"

class PokemonBattle {
public:
    enum class Kind { Wild, Gym, Trainer };
    /** How it ended (None while it goes on). */
    enum class End { None, Won, Lost, Caught, Ran, Passed, BoxFull, Error };

    // The Start* calls return false when no Pokémon can fight (end() stays None) or the save could not be read
    // (end() is Error).
    /** A wild encounter (the front pending event). */
    bool StartWild(const pokemon::PendingEvent& event);
    /** A road trainer met while reading (the front pending event). */
    bool StartTrainer(const pokemon::PendingEvent& event);
    /** A gym leader, an Elite Four member or the Champion (1..13). */
    bool StartGym(uint8_t gym_index);

    Kind kind() const { return kind_; }
    End end() const { return end_; }
    const pokemon::BattleCombatant& player() const { return player_; }
    const pokemon::BattleCombatant& opponent() const { return opponent_; }
#ifdef POKEMON_SERVICE_HOST_TEST
    // Host tests only (tools/sim/battle_test.cc): stage a fight state a real battle reaches only by chance.
    pokemon::BattleCombatant& player_for_test() { return player_; }
    pokemon::BattleCombatant& opponent_for_test() { return opponent_; }
#endif
    int party_slot() const { return slot_; }
    /** What happened in the last action, lines separated by '\n'. */
    const std::string& log() const { return log_; }
    /** The closing message once end() is not None. */
    const std::string& result_text() const { return result_; }
    /** The player's Pokémon fainted (or was blown away): a replacement must be chosen. */
    bool must_switch() const { return must_switch_; }
    /** The record of the Pokémon just caught (End::Caught), else 0. */
    uint32_t caught_record() const { return caught_; }
    uint8_t gym_index() const { return gym_index_; }
    uint8_t trainer_class() const { return road_class_; }
    /** The trainer's or leader's name ("" for a wild Pokémon). */
    std::string TrainerName() const;
    /** Opponent Pokémon this trainer has left, counting the one out (0 for wild). */
    int OpponentsLeft() const;

    /**
     * The move the player's Pokémon must use this turn, with no choice to make (as the game does):
     * BATTLE_MOVE_SLOTS while it recharges or when no move can be used (Struggle), the slot of a move
     * it is in the middle of (Fly, Dig, Bide, Wrap...). -1: the player picks a move.
     */
    int ForcedSlot();
    /** A move the player may pick: learned, with PP, not disabled. */
    bool MoveUsable(int slot) const;
    /** Use move slot `slot` of the player's Pokémon (BATTLE_MOVE_SLOTS: Struggle or a recharge turn). */
    void Fight(int slot);
    // The turn the last Fight resolved, with both fighters as they were right after it (before a fainted
    // opponent is replaced by the next one): for its move effects.
    struct TurnView {
        pokemon::BattleTurnResult result;
        pokemon::BattleCombatant player, opponent;
    };
    /** That turn, once; false if none. */
    bool TakeTurn(TurnView& out) {
        if (!has_turn_) return false;
        has_turn_ = false;
        out = last_turn_;
        return true;
    }
    /** Throw a ball (wild only). */
    void Throw(pokemon::BallKind ball);
    /** Try to run (wild only). */
    void Run();
    /** Give up a trainer or gym battle: a road trainer counts it as a loss, a gym records nothing. */
    void Forfeit();
    /**
     * Mid-charge, mid-trap (its own Wrap or the opponent's), bracing for Bide, or recharging: Gen 1
     * offers no menu then, so only FIGHT (which repeats the move) is allowed, not a switch, item or escape.
     */
    bool Locked() const {
        return player_.forcedMoveId != 0 || player_.bideTurnsRemaining > 0 || player_.trappedTurnsRemaining > 0 ||
               player_.mustRecharge;
    }
    /** Send out party member `slot`; voluntary switches cost the turn. */
    bool Switch(int slot);
    /**
     * Use a medicine on party member `target` (the one fighting or another); costs the turn.
     * `move_slot`: the move an Ether fills (-1 for every other item).
     */
    bool UseMedicine(uint8_t item_id, int target, int move_slot = -1);
    /** Use an X Attack, Guard Spec. ... on the fighter; costs the turn. */
    bool UseBoost(uint8_t item_id);

    /** Party members that could be sent out now (alive, not the one fighting). */
    std::vector<int> SwitchTargets();
    /** The party as of the last refresh. */
    const pokemon::PokemonSnapshot& snapshot() const { return snap_; }
    /** Reload the party from the save (after anything that changes it). */
    bool Refresh();

    static std::string SpeciesName(uint16_t species);
    static const char* TrainerClassName(uint8_t trainer_class);

private:
    bool SetupPlayer(int slot, bool carry);
    void SetupOpponent(uint16_t species, uint8_t level, const uint8_t* fixed_moves, pokemon::Gender gender, bool shiny,
                       bool carry);
    void SetupTeamOpponent(size_t index, bool carry);
    int FirstUsableSlot();
    int UsableCount();
    bool HasHp(int slot);
    void SavePlayer();
    void AfterTurn(const pokemon::BattleTurnResult& r);
    void AfterOpponentOnlyTurn(const pokemon::BattleTurnResult& r);
    void OpponentTurnAfter(const std::string& line);
    void OpponentDown();
    void PlayerDown();
    void AdvanceOrFinish(bool player_also_fainted);
    void FinishTrainer(bool won, bool player_also_fainted);
    void FinishGym(bool won, bool player_also_fainted);
    void LoseWildOrTrainer();
    void SyncPlayerAfterXp();
    void Finish(End end, const std::string& text);
    std::string Action(const pokemon::BattleCombatant& attacker, const pokemon::BattleCombatant& defender,
                       const pokemon::BattleActionResult& r) const;
    std::string Turn(const pokemon::BattleTurnResult& r) const;
    pokemon::GymTeamMember TeamMember(size_t position) const;
    bool TrainerAct(std::string& line);
    void SendOutInstead(size_t position);
    bool Fail() { // a battle that could not start because of the card
        end_ = End::Error;
        return false;
    }
    void SettleForBattleKind(pokemon::BattleTurnResult& r);

    pokemon::PokemonService& game_ = pokemon::devicePokemonService();
    pokemon::PokemonSnapshot snap_{};
    pokemon::BattleCombatant player_{}, opponent_{};
    int slot_ = -1;
    Kind kind_ = Kind::Wild;
    End end_ = End::None;
    std::string log_, result_;
    bool must_switch_ = false;
    uint8_t run_attempts_ = 0;
    uint8_t gym_index_ = 0;
    size_t team_progress_ = 0;
    pokemon::TrainerTeam road_team_{};
    uint8_t road_class_ = 0;
    uint32_t caught_ = 0;
    TurnView last_turn_{};
    bool has_turn_ = false;
    int heal_charges_ = 0;             // gym leaders heal up to twice, road trainers never
    std::array<size_t, pokemon::MAX_GYM_TEAM_SIZE> order_{}; // the team order; the AI may swap members in
    struct Bench {                     // a member sent back keeps its HP, status and PP
        bool saved = false;
        uint16_t hp = 0;
        pokemon::Ailment status = pokemon::Ailment::None;
        uint8_t turns = 0;
        std::array<uint8_t, pokemon::BATTLE_MOVE_SLOTS> pp{};
    };
    std::array<Bench, pokemon::MAX_GYM_TEAM_SIZE> bench_{};
};
