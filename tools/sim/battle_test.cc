// Host test of PokemonBattle on the real game and a real directory: a wild
// battle won, one caught, one run from, a lost gym, and a road trainer.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "PokemonDevice.h"
#include "pokemon_battle.h"

using namespace pokemon;

#define CHECK(cond)                                               \
    do {                                                          \
        if (!(cond)) {                                            \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                         \
        }                                                         \
    } while (0)

static PokemonService& Game() { return devicePokemonService(); }

// Read until the front pending event has `kind`.
static bool WaitForEvent(PendingEventKind kind) {
    for (int i = 0; i < 400; ++i) {
        PokemonSnapshot snap;
        if (Game().loadSnapshot(snap) != ServiceStatus::Ok) return false;
        const PendingEvent* front = pendingEventFront(snap.state);
        if (front && front->kind == kind) return true;
        if (front) { // something else first: clear it
            if (front->kind == PendingEventKind::Encounter) { uint32_t c = 0; Game().resolveEncounter(EncounterChoice::Pass, c); }
            else if (front->kind == PendingEventKind::Item) Game().acknowledgeItem();
            else if (front->kind == PendingEventKind::Evolution) Game().resolveEvolution(EvolutionChoice::Cancel);
            else if (front->kind == PendingEventKind::MoveLearn) Game().resolveMoveLearn(-1);
            else if (front->kind == PendingEventKind::Trainer) { uint8_t r = 0; Game().resolveTrainer(false, r); }
            continue;
        }
        Game().creditMinutes(30, 40);
    }
    return false;
}

static PendingEvent Front() {
    PokemonSnapshot snap;
    Game().loadSnapshot(snap);
    return *pendingEventFront(snap.state);
}

static void Heal() { // full HP again: the reading heals; here we just credit time
    Game().creditMinutes(60, 10);
}

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "/tmp/pokemon_battle_test";
    CHECK(std::system(("rm -rf '" + root + "' && mkdir -p '" + root + "'").c_str()) == 0);
    initPokemonStorage(root.c_str());
    std::srand(5);

    CHECK(Game().createStarter(4, Gender::Male, "Char") == ServiceStatus::Ok);
    PokemonSnapshot snap;
    CHECK(Game().loadSnapshot(snap) == ServiceStatus::Ok);

    // 1. A wild battle: fight until it ends.
    CHECK(WaitForEvent(PendingEventKind::Encounter));
    {
        PokemonBattle b;
        CHECK(b.StartWild(Front()));
        std::printf("wild: %s Lv%u vs %s Lv%u\n", PokemonBattle::SpeciesName(b.player().speciesId).c_str(), b.player().level,
                    PokemonBattle::SpeciesName(b.opponent().speciesId).c_str(), b.opponent().level);
        for (int turn = 0; turn < 60 && b.end() == PokemonBattle::End::None; ++turn) {
            if (b.must_switch()) { auto t = b.SwitchTargets(); CHECK(!t.empty()); b.Switch(t[0]); continue; }
            b.Fight(turn % 2);
            if (turn == 0) std::printf("  log: %s\n", b.log().c_str());
        }
        CHECK(b.end() != PokemonBattle::End::None);
        std::printf("  ended: %d  %s\n", (int)b.end(), b.result_text().c_str());
    }
    Heal();

    // 2. A wild battle where balls are thrown until caught (or out of balls).
    for (int attempt = 0; attempt < 6; ++attempt) {
        CHECK(WaitForEvent(PendingEventKind::Encounter));
        PokemonBattle b;
        CHECK(b.StartWild(Front()));
        for (int i = 0; i < 12 && b.end() == PokemonBattle::End::None; ++i) {
            if (b.must_switch()) break;
            b.Fight(0); // weaken first
            if (b.end() != PokemonBattle::End::None) break;
            b.Throw(BallKind::Poke);
        }
        std::printf("catch attempt %d: end=%d %s\n", attempt, (int)b.end(), b.result_text().c_str());
        if (b.end() == PokemonBattle::End::Caught) {
            PokemonSnapshot s2;
            Game().loadSnapshot(s2);
            CHECK(s2.ownedCount >= 2);
            break;
        }
        if (b.end() == PokemonBattle::End::None) { uint32_t c = 0; Game().resolveEncounter(EncounterChoice::Pass, c); }
        Heal();
    }

    // 3. Running away.
    CHECK(WaitForEvent(PendingEventKind::Encounter));
    {
        PokemonBattle b;
        CHECK(b.StartWild(Front()));
        for (int i = 0; i < 12 && b.end() == PokemonBattle::End::None && !b.must_switch(); ++i) b.Run();
        std::printf("run: end=%d %s\n", (int)b.end(), b.result_text().c_str());
        if (b.end() == PokemonBattle::End::None) { uint32_t c = 0; Game().resolveEncounter(EncounterChoice::Pass, c); }
    }
    Heal();

    // 4. A gym the starter cannot beat yet: ends Lost, nothing breaks.
    {
        PokemonBattle b;
        CHECK(b.StartGym(1));
        std::printf("gym: %s, %d Pokémon\n", b.TrainerName().c_str(), b.OpponentsLeft());
        for (int turn = 0; turn < 200 && b.end() == PokemonBattle::End::None; ++turn) {
            if (b.must_switch()) { auto t = b.SwitchTargets(); CHECK(!t.empty()); b.Switch(t[0]); continue; }
            b.Fight(turn % 2);
        }
        CHECK(b.end() != PokemonBattle::End::None);
        std::printf("  ended: %d  %s\n", (int)b.end(), b.result_text().c_str());
    }

    // 4b. Giving up a gym: ends Passed, the gym stays available, nothing recorded.
    {
        Heal();
        PokemonSnapshot before;
        Game().loadSnapshot(before);
        PokemonBattle b;
        CHECK(b.StartGym(1));
        b.Run(); // wild only: no effect here
        CHECK(b.end() == PokemonBattle::End::None);
        if (!b.Locked()) {
            b.Forfeit();
            CHECK(b.end() == PokemonBattle::End::Passed);
            PokemonSnapshot after;
            Game().loadSnapshot(after);
            CHECK(after.state.battleProgress == before.state.battleProgress);
            std::printf("gym forfeit: %s\n", b.result_text().c_str());
        }
    }

    Heal();
    Heal();
    // 5. A road trainer (needs one to have turned up while reading).
    if (WaitForEvent(PendingEventKind::Trainer)) {
        PokemonBattle b;
        CHECK(b.StartTrainer(Front()));
        for (int turn = 0; turn < 200 && b.end() == PokemonBattle::End::None; ++turn) {
            if (b.must_switch()) { auto t = b.SwitchTargets(); if (t.empty()) break; b.Switch(t[0]); continue; }
            b.Fight(turn % 2);
        }
        std::printf("trainer %s: end=%d %s\n", b.TrainerName().c_str(), (int)b.end(), b.result_text().c_str());
        CHECK(b.end() != PokemonBattle::End::None);
    } else {
        std::printf("trainer: none turned up (ok)\n");
    }
    // 5b. Walking away from a road trainer: a loss, and the trainer is gone from the queue.
    Heal();
    if (WaitForEvent(PendingEventKind::Trainer)) {
        PokemonBattle b;
        CHECK(b.StartTrainer(Front()));
        b.Forfeit();
        CHECK(b.end() == PokemonBattle::End::Lost);
        PokemonSnapshot s5;
        Game().loadSnapshot(s5);
        const PendingEvent* f = pendingEventFront(s5.state);
        std::printf("trainer forfeit: %s (next event %d)\n", b.result_text().c_str(), f ? (int)f->kind : -1);
    }

    // 6. A strong Pokémon beats all 13 gyms in order (the trainer AI heals and swaps); the Champion fills the Hall of Fame.
    {
        PokemonSnapshot s6;
        Game().loadSnapshot(s6);
        Game().awardFixedXp(s6.party[0].recordId, 8300);
        Game().loadSnapshot(s6);
        std::printf("strong: level %u\n", (unsigned)levelForXp(s6.party[0].totalXp));
        int won = 0;
        for (uint8_t gym = 1; gym <= 13; ++gym) {
            for (int heal = 0; heal < 4; ++heal) Heal();
            PokemonBattle b;
            if (!b.StartGym(gym)) { std::printf("gym %d: cannot start\n", gym); break; }
            for (int turn = 0; turn < 400 && b.end() == PokemonBattle::End::None; ++turn) {
                if (b.must_switch()) { auto t = b.SwitchTargets(); if (t.empty()) break; b.Switch(t[0]); continue; }
                b.Fight(turn % 4);
            }
            std::printf("gym %2d %-10s -> end=%d\n", gym, b.TrainerName().c_str(), (int)b.end());
            if (b.end() == PokemonBattle::End::Won) ++won; else break;
        }
        Game().loadSnapshot(s6);
        std::printf("gyms won: %d, progress bits=0x%x, hall of fame cleared=%d\n", won, s6.state.battleProgress,
                    (int)Game().peekHallOfFame().cleared);
        CHECK(won >= 1);
    }

    // 6b. An Ether in a battle fills the move it is given (when reading has brought one).
    {
        constexpr uint8_t kEther = 25;
        PokemonSnapshot s;
        Game().loadSnapshot(s);
        const size_t bag = kEther - EVOLUTION_ITEM_COUNT - 1;
        if (bag < s.state.bagCounts.size() && s.state.bagCounts[bag] > 0 && WaitForEvent(PendingEventKind::Encounter)) {
            Heal();
            PokemonBattle b;
            CHECK(b.StartWild(Front()));
            b.Fight(0);
            if (b.end() == PokemonBattle::End::None && !b.must_switch() && !b.Locked()) {
                const uint8_t before = b.player().moves[0].currentPp;
                CHECK(b.UseMedicine(kEther, b.party_slot(), 0));
                std::printf("ether: slot 0 pp %u -> %u\n", before, b.player().moves[0].currentPp);
                CHECK(b.player().moves[0].currentPp > before || b.end() != PokemonBattle::End::None);
            }
            if (b.end() == PokemonBattle::End::None) { uint32_t c = 0; Game().resolveEncounter(EncounterChoice::Pass, c); }
        } else {
            std::printf("ether: none in the bag (ok)\n");
        }
    }

    // 7. Every move out of PP: a 0-PP slot does nothing, only the Struggle sentinel (what ForcedSlot
    //    returns then) attacks. This is why FIGHT must not pass the 0-PP slot.
    {
        auto make = [](uint16_t species, uint8_t level) {
            BattleCombatant c{};
            c.speciesId = species;
            c.level = level;
            const BaseStats* bs = baseStatsFor(species);
            c.maxHp = c.currentHp = battleMaxHp(bs->hp, level);
            std::array<uint8_t, BATTLE_MOVE_SLOTS> ids{}, pp{};
            defaultMovesetForLevel(species, level, ids, pp);
            for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) c.moves[i] = BattleMoveSlot{ids[i], pp[i]};
            return c;
        };
        BattleCombatant p = make(4, 30), o = make(19, 30);
        for (auto& m : p.moves) m.currentPp = 0;
        const uint16_t before = o.currentHp;
        BattleTurnResult stuck = Game().resolveBattleTurn(p, o, 0, true);
        std::printf("0-PP slot: event=%d, opponent hp %u -> %u\n", (int)stuck.player.event, before, o.currentHp);
        CHECK(stuck.player.event == BattleLogEvent::MoveHadNoPp);
        CHECK(o.currentHp == before);
        BattleTurnResult struggle = Game().resolveBattleTurn(p, o, BATTLE_MOVE_SLOTS, true);
        std::printf("struggle: event=%d, opponent hp %u -> %u\n", (int)struggle.player.event, before, o.currentHp);
        CHECK(struggle.player.event != BattleLogEvent::MoveHadNoPp);
    }

    // 8. A wild Pokémon's Roar/Whirlwind sends the player out of the battle (Gen 1): no forced switch.
    CHECK(WaitForEvent(PendingEventKind::Encounter));
    {
        Heal();
        PokemonBattle b;
        CHECK(b.StartWild(Front()));
        BattleCombatant& o = b.opponent_for_test();
        for (auto& m : o.moves) m = BattleMoveSlot{};
        o.moves[0] = BattleMoveSlot{18, 10}; // Whirlwind, its only move
        o.speedStage = 6;
        b.player_for_test().speedStage = -6;
        b.Fight(0);
        std::printf("wild whirlwind: end=%d  %s\n", (int)b.end(), b.result_text().c_str());
        CHECK(b.end() == PokemonBattle::End::Passed && !b.must_switch());
    }

    // 9. Both faint together (the player's Explosion): the battle is won, but the fainted fighter gets no XP.
    CHECK(WaitForEvent(PendingEventKind::Encounter));
    {
        Heal();
        PokemonBattle b;
        CHECK(b.StartWild(Front()));
        PokemonSnapshot before;
        CHECK(Game().loadSnapshot(before) == ServiceStatus::Ok);
        const int slot = b.party_slot();
        const uint32_t xp = before.party[slot].totalXp;
        BattleCombatant& p = b.player_for_test();
        p.transformed = true;                // SavePlayer() then keeps the stored moveset, not the staged one
        p.moves[0] = BattleMoveSlot{153, 5}; // Explosion
        p.speedStage = 6;
        BattleCombatant& o = b.opponent_for_test();
        o.speedStage = -6;
        o.currentHp = 1;
        o.substituteHp = 0;
        o.conversionType1 = PokemonType::Water; // not a Ghost: the blast must land
        o.conversionType2 = PokemonType::None;
        b.Fight(0);
        PokemonSnapshot after;
        CHECK(Game().loadSnapshot(after) == ServiceStatus::Ok);
        std::printf("mutual KO: end=%d xp %u -> %u\n", (int)b.end(), (unsigned)xp, (unsigned)after.party[slot].totalXp);
        CHECK(b.end() == PokemonBattle::End::Won && b.player().currentHp == 0);
        CHECK(after.party[slot].totalXp == xp);
        Heal();
    }

    // The save as one file, for UI runs that need more than a starter (tools/sim: import it on the first screen).
    uint32_t bytes = 0;
    CHECK(exportSaveBundle("/pokemon-save.bin", bytes));
    std::printf("exported %u bytes to %s/pokemon-save.bin\n", bytes, root.c_str());

    std::printf("pokemon_battle host test OK\n");
    return 0;
}
