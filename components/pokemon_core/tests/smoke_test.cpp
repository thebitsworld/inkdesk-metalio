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

  std::printf("pokemon_core host smoke test OK\n");
  return 0;
}
