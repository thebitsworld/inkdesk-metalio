// Host smoke test for pokemon_core: data tables, reading credit, save codec.
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "PokemonBattle.h"
#include "PokemonBattleStoreCodec.h"
#include "PokemonCrc32.h"
#include "PokemonGame.h"
#include "PokemonSpecies.h"
#include "PokemonStoreCodec.h"
#include "PokemonTypes.h"

using namespace pokemon;

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
      std::exit(1);                                                   \
    }                                                                 \
  } while (0)

static uint32_t g_seed = 12345;
static uint32_t rngBelow(void*, uint32_t upper) {
  g_seed = g_seed * 1664525u + 1013904223u;
  return upper ? (g_seed >> 8) % upper : 0;
}

static uint32_t zeroBelow(void*, uint32_t) { return 0; }

static BattleCombatant combatant(uint16_t speciesId, uint8_t level, uint8_t moveId) {
  BattleCombatant c{};
  c.speciesId = speciesId;
  c.level = level;
  const BaseStats* stats = baseStatsFor(speciesId);
  c.maxHp = battleMaxHp(stats->hp, level);
  c.currentHp = c.maxHp;
  c.moves[0] = {moveId, 10};
  return c;
}

int main() {
  // 1. Generated species table.
  const SpeciesData* bulba = speciesData(1);
  const SpeciesData* mew = speciesData(151);
  CHECK(bulba && mew);
  CHECK(std::string_view(bulba->name) == "Bulbasaur");
  CHECK(speciesData(0) == nullptr);
  CHECK(!evolutionsFor(1).empty());

  // 2. Reading credit: 10 hours of active reading levels the leader and
  //    produces encounters / items.
  PokemonState state{};
  PokemonRecord leader{};
  leader.recordId = 1;
  leader.speciesId = 1;
  leader.caughtLevel = 5;
  leader.gender = Gender::Male;
  leader.origin = Origin::Starter;
  leader.totalXp = xpRequired(leader.caughtLevel);
  state.partyRecordIds[0] = leader.recordId;

  RandomSource random{nullptr, rngBelow};
  const auto before = leader.totalXp;
  unsigned applied = 0, events = 0;
  for (int i = 0; i < 40; ++i) {
    CreditResult r = applyCreditedMinutes(state, leader, 15, 10 + i, OwnedEvolutionNeeds{}, random);
    if (r.status == CreditStatus::Applied) ++applied;
    if (r.generatedEvent != PendingEventKind::None) ++events;
  }
  std::printf("applied=%u events=%u xp %u -> %u lifetimeMinutes=%u\n", applied, events,
              (unsigned)before, (unsigned)leader.totalXp, (unsigned)state.lifetimeMinutes);
  CHECK(applied > 0);
  CHECK(leader.totalXp > before);
  CHECK(state.lifetimeMinutes == 600);

  // 3. Save codec round trip.
  StateBytes bytes{};
  CHECK(encodeState(state, bytes));
  PokemonState back{};
  CHECK(decodeState(bytes, back));
  CHECK(back.lifetimeMinutes == state.lifetimeMinutes);
  CHECK(back.partyRecordIds == state.partyRecordIds);

  // 4. CRC-32 check value (IEEE / zlib).
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK((updatePokemonCrc32(0xFFFFFFFFU, check, sizeof(check)) ^ 0xFFFFFFFFU) == 0xCBF43926U);

  // 5. Battle store file: round trip, and corrupt/truncated bytes rejected.
  BattleStoreState battleState{};
  BattleRecordEntry entry{};
  entry.recordId = 7;
  entry.moves = {33, 45, 0, 0};
  entry.pp = {35, 40, 0, 0};
  entry.currentHp = 20;
  entry.status = Ailment::Poison;
  entry.toxicCounter = 2;
  CHECK(upsertBattleEntry(battleState, entry));
  BattleStoreFileBytes battleBytes{};
  size_t battleSize = 0;
  CHECK(encodeBattleStoreFile(battleState, 3, battleBytes, battleSize));
  BattleStoreState battleBack{};
  uint32_t battleSequence = 0;
  CHECK(decodeBattleStoreFile(battleBytes.data(), battleSize, battleBack, battleSequence));
  CHECK(battleBack == battleState && battleSequence == 3);
  CHECK(!decodeBattleStoreFile(battleBytes.data(), battleSize - 1, battleBack, battleSequence));
  battleBytes[12] ^= 0x01U;
  CHECK(!decodeBattleStoreFile(battleBytes.data(), battleSize, battleBack, battleSequence));

  // 6. Confusion's typeless self-hit gets no STAB, even for a single-typed
  //    Pokemon (empty secondary type): Charmander L50 hits itself for
  //    ((22*40*57)/(50*48)+2) = 22, at the lowest 85% roll = 18.
  RandomSource zero{nullptr, zeroBelow};
  BattleCombatant confused = combatant(4, 50, 10);
  confused.status = Ailment::Confusion;
  confused.statusTurns = 3;
  BattleCombatant foe = combatant(7, 50, 33);
  BattleTurnResult turn = stepPlayerOnlyTurn(confused, foe, 0, zero);
  CHECK(turn.player.event == BattleLogEvent::ConfusionSelfHit);
  CHECK(confused.maxHp - confused.currentHp == 18);

  // 7. A one-hit-KO move breaks a Substitute outright, even one holding more
  //    HP than the Pokemon behind it.
  BattleCombatant driller = combatant(34, 50, 32);  // Nidoking, Horn Drill
  BattleCombatant decoy = combatant(4, 50, 10);
  decoy.currentHp = 5;
  decoy.substituteHp = 30;
  turn = stepPlayerOnlyTurn(driller, decoy, 0, zero);
  CHECK(turn.player.event == BattleLogEvent::OneHitKo);
  CHECK(decoy.substituteHp == 0 && decoy.currentHp == 5);

  // 8. A wild Abra (Teleport is all it knows) moving first is gone before the
  //    player's move: no hit lands on it, no KO and XP for a Pokemon that left.
  BattleCombatant slowpoke = combatant(4, 5, 10);    // Charmander L5, Scratch
  BattleCombatant abra = combatant(63, 30, 100);     // Abra L30, Teleport
  abra.currentHp = 1;                                // one Scratch would KO it
  turn = stepBattle(slowpoke, abra, 0, zero, /*wildEncounter=*/true);
  CHECK(!turn.playerFirst);
  CHECK(turn.opponent.event == BattleLogEvent::Teleported);
  CHECK(!turn.player.acted && abra.currentHp == 1 && turn.outcome == BattleOutcome::InProgress);

  //    And the player's own escape moving second ends it too: no poison tick
  //    after it has left (this one would have fainted it).
  BattleCombatant escaper = combatant(63, 5, 100);   // Abra L5, Teleport
  escaper.status = Ailment::Poison;
  escaper.currentHp = 1;
  BattleCombatant fast = combatant(25, 50, 45);      // Pikachu L50, Growl
  turn = stepBattle(escaper, fast, 0, zero, /*wildEncounter=*/true);
  CHECK(!turn.playerFirst && turn.player.event == BattleLogEvent::Teleported);
  CHECK(escaper.currentHp == 1 && turn.outcome == BattleOutcome::InProgress);

  // 9. Gen 1: a wild Pokemon's Roar/Whirlwind ends the battle (no forced
  //    switch) - moving first, the player's move never resolves...
  BattleCombatant rat = combatant(19, 5, 33);        // Rattata L5, Tackle
  BattleCombatant gust = combatant(18, 50, 18);      // Pidgeot L50, Whirlwind
  turn = stepBattle(rat, gust, 0, zero, /*wildEncounter=*/true);
  CHECK(!turn.playerFirst && turn.opponent.event == BattleLogEvent::ForcedSwitch);
  CHECK(!turn.player.acted && gust.currentHp == gust.maxHp && turn.outcome == BattleOutcome::InProgress);
  //    ...and moving second, no end-of-turn tick runs after it.
  BattleCombatant quick = combatant(18, 50, 45);     // Pidgeot L50, Growl
  quick.status = Ailment::Poison;
  quick.currentHp = 1;
  BattleCombatant pidgey = combatant(16, 5, 18);     // Pidgey L5, Whirlwind
  turn = stepBattle(quick, pidgey, 0, zero, /*wildEncounter=*/true);
  CHECK(turn.playerFirst && turn.opponent.event == BattleLogEvent::ForcedSwitch);
  CHECK(quick.currentHp == 1 && turn.outcome == BattleOutcome::InProgress);
  //    The same after a turn of the wild Pokemon's own (a ball that missed, a
  //    switch, an item): no tick after it left - that one fainted the player's
  //    Pokemon, saved at 0 HP, in a battle already over.
  for (const uint8_t leaveMove : {uint8_t{100}, uint8_t{18}}) {  // Teleport, Whirlwind
    BattleCombatant sick = combatant(19, 5, 33);
    sick.status = Ailment::Poison;
    sick.currentHp = 1;
    BattleCombatant leaver = combatant(63, 30, leaveMove);
    turn = stepOpponentOnlyTurn(sick, leaver, zero, /*wildEncounter=*/true);
    CHECK(turn.opponent.event == BattleLogEvent::Teleported || turn.opponent.event == BattleLogEvent::ForcedSwitch);
    CHECK(sick.currentHp == 1 && turn.outcome == BattleOutcome::InProgress);
    BattleCombatant sick2 = combatant(19, 5, 33);  // a trainer's: the turn ends as usual
    sick2.status = Ailment::Poison;
    sick2.currentHp = 1;
    BattleCombatant leaver2 = combatant(63, 30, leaveMove);
    turn = stepOpponentOnlyTurn(sick2, leaver2, zero);
    CHECK(sick2.currentHp == 0 && turn.outcome == BattleOutcome::OpponentWon);
  }

  // 10. In a trainer battle, a Pokemon blown away by Roar/Whirlwind before it
  //     acted no longer makes its move - on either side.
  BattleCombatant blower = combatant(18, 50, 18);    // Pidgeot L50, Whirlwind
  BattleCombatant target = combatant(19, 5, 33);     // Rattata L5, Tackle
  turn = stepBattle(blower, target, 0, zero, false, /*playerCanBeForcedOut=*/false, /*opponentCanBeForcedOut=*/true);
  CHECK(turn.playerFirst && turn.player.event == BattleLogEvent::ForcedSwitch);
  CHECK(!turn.opponent.acted && blower.currentHp == blower.maxHp);
  //     With nobody to send out instead, it stays and acts as usual.
  turn = stepBattle(blower, target, 0, zero, false, false, false);
  CHECK(turn.opponent.acted && blower.currentHp < blower.maxHp);
  BattleCombatant mine = combatant(19, 5, 33);
  BattleCombatant theirs = combatant(18, 50, 18);
  turn = stepBattle(mine, theirs, 0, zero, false, /*playerCanBeForcedOut=*/true, false);
  CHECK(!turn.playerFirst && turn.opponent.event == BattleLogEvent::ForcedSwitch);
  CHECK(!turn.player.acted && theirs.currentHp == theirs.maxHp);

  // 11. A trapper that loses its turn (full paralysis) lets go: the lock and
  //     the target's trap end together instead of drifting apart.
  BattleCombatant wrapper = combatant(23, 20, 35);   // Ekans L20, Wrap
  wrapper.status = Ailment::Paralysis;
  wrapper.forcedMoveId = 35;
  wrapper.forcedTurnsRemaining = 2;
  BattleCombatant held = combatant(19, 20, 33);
  held.trappedTurnsRemaining = 3;
  turn = stepPlayerOnlyTurn(wrapper, held, 0, zero);  // a 0 roll: fully paralyzed
  CHECK(turn.player.event == BattleLogEvent::StatusPreventedMove);
  CHECK(wrapper.forcedMoveId == 0 && wrapper.forcedTurnsRemaining == 0 && held.trappedTurnsRemaining == 0);

  // 12. A hit that type effectiveness rounds down to 0 damage misses (Gen 1):
  //     Bulbasaur L2's Vine Whip (base 2, STAB 3) at 0.25x vs. Charizard.
  RandomSource high{nullptr, [](void*, uint32_t upper) -> uint32_t { return upper ? upper - 1 : 0; }};  // no crit
  BattleCombatant sprout = combatant(1, 2, 22);
  BattleCombatant zard = combatant(6, 100, 33);
  turn = stepPlayerOnlyTurn(sprout, zard, 0, high);
  CHECK(turn.player.event == BattleLogEvent::MoveMissed && zard.currentHp == zard.maxHp);

  // 13. Gen 1 only consults the type chart for a status move's ailment in
  //     Thunder Wave's case: Glare paralyzes a Ghost-type, Thunder Wave fails
  //     on a Ground-type; and Body Slam never paralyzes a Normal-type.
  BattleCombatant glarer = combatant(24, 50, 137);   // Arbok, Glare
  BattleCombatant ghost = combatant(92, 50, 33);     // Gastly
  turn = stepPlayerOnlyTurn(glarer, ghost, 0, zero);
  CHECK(ghost.status == Ailment::Paralysis);
  BattleCombatant zapper = combatant(25, 50, 86);    // Pikachu, Thunder Wave
  BattleCombatant rock = combatant(74, 50, 33);      // Geodude
  turn = stepPlayerOnlyTurn(zapper, rock, 0, zero);
  CHECK(turn.player.event == BattleLogEvent::MoveNoEffect && rock.status == Ailment::None);
  BattleCombatant slammer = combatant(19, 10, 34);   // Rattata, Body Slam
  BattleCombatant bull = combatant(128, 100, 33);    // Tauros (Normal)
  turn = stepPlayerOnlyTurn(slammer, bull, 0, zero);
  CHECK(bull.currentHp < bull.maxHp && bull.status == Ailment::None);

  // 14. An Evolution prompt gone stale while queued (the record no longer
  //     meets the rule) drops itself on either answer instead of jamming the
  //     queue; a valid one still evolves.
  PokemonState evoState{};
  PokemonRecord bulb{};
  bulb.recordId = 1;
  bulb.speciesId = 1;
  bulb.caughtLevel = 5;
  bulb.gender = Gender::Male;
  bulb.origin = Origin::Starter;
  bulb.totalXp = xpRequired(5);
  evoState.partyRecordIds[0] = 1;
  const PendingEvent evolve{1, 2, 0, Gender::Unknown, EvolutionItem::None, PendingEventKind::Evolution};
  for (const EvolutionChoice choice : {EvolutionChoice::Evolve, EvolutionChoice::Cancel}) {
    CHECK(enqueuePendingEvent(evoState, evolve));
    RecordMutation mutation{};
    CHECK(resolveEvolution(evoState, bulb, choice, mutation));
    CHECK(bulb.speciesId == 1 && mutation.kind == RecordMutationKind::None && pendingEventFront(evoState) == nullptr);
  }
  bulb.totalXp = xpRequired(16);
  CHECK(enqueuePendingEvent(evoState, evolve));
  RecordMutation evolved{};
  CHECK(resolveEvolution(evoState, bulb, EvolutionChoice::Evolve, evolved));
  CHECK(bulb.speciesId == 2 && evolved.kind == RecordMutationKind::Replace && pendingEventFront(evoState) == nullptr);

  std::printf("pokemon_core host smoke test OK\n");
  return 0;
}
