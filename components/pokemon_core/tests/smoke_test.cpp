// Host smoke test for pokemon_core: data tables, reading credit, save codec.
#include <cstdio>
#include <cstdlib>
#include <string_view>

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

  std::printf("pokemon_core host smoke test OK\n");
  return 0;
}
