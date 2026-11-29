// Host test for PokemonService on a real directory: starter, reading credit
// from page turns, and the state surviving a "reboot" (new objects).
#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "HalStorage.h"
#include "PokemonService.h"

using namespace pokemon;

#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                               \
    }                                                             \
  } while (0)

static uint32_t g_seed = 99;
static uint32_t rngBelow(void*, uint32_t upper) {
  g_seed = g_seed * 1664525u + 1013904223u;
  return upper ? (g_seed >> 8) % upper : 0;
}

// What the device keeps in statics, as objects we can drop and recreate.
struct Game {
  PokemonStore store;
  PokemonBattleStore battle;
  std::unique_ptr<PokemonIvEvStore> ivev = std::make_unique<PokemonIvEvStore>();
  PokemonHallOfFameStore hof;
  PokemonService service{store, battle, *ivev, hof, {nullptr, rngBelow}};
};

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : "/tmp/pokemon_service_test";
  CHECK(std::system(("rm -rf '" + root + "' && mkdir -p '" + root + "'").c_str()) == 0);
  storage::setRoot(root.c_str());

  uint32_t xpAfterReading = 0;
  {
    auto g = std::make_unique<Game>();
    PokemonService& s = g->service;

    PokemonSnapshot snap{};
    CHECK(s.loadSnapshot(snap) == ServiceStatus::Empty);
    CHECK(s.createStarter(1, Gender::Male, "Bulby") == ServiceStatus::Ok);
    CHECK(s.createStarter(4, Gender::Male, "Again") == ServiceStatus::AlreadyStarted);

    CHECK(s.loadSnapshot(snap) == ServiceStatus::Ok);
    CHECK(snap.partyCount == 1 && snap.party[0].speciesId == 1);
    const uint32_t xp0 = snap.party[0].totalXp;

    // 20 minutes of reading: a page turn every 45 s, 30 % into the book.
    CHECK(s.beginReadingSession());
    s.setBookProgressPercent(30);
    uint32_t now = 1000;
    for (int i = 0; i < 27; ++i) {
      now += 45000;
      s.onSuccessfulPageTurn(now);
      s.checkpointIfDue(now);
    }
    s.flushOnExit(now);

    CHECK(s.loadSnapshot(snap) == ServiceStatus::Ok);
    xpAfterReading = snap.party[0].totalXp;
    std::printf("reading 20 min: xp %u -> %u, lifetimeMinutes=%u, credited %us in session\n", (unsigned)xp0,
                (unsigned)xpAfterReading, (unsigned)snap.state.lifetimeMinutes, (unsigned)s.sessionCreditedSeconds());
    CHECK(xpAfterReading > xp0);
    CHECK(snap.state.lifetimeMinutes >= 15);
  }

  // Reboot: fresh objects, same files.
  {
    auto g = std::make_unique<Game>();
    PokemonSnapshot snap{};
    CHECK(g->service.loadSnapshot(snap) == ServiceStatus::Ok);
    CHECK(snap.party[0].totalXp == xpAfterReading);
    CHECK(snap.party[0].nickname[0] == 'B');
    std::printf("after reboot: xp=%u nickname=%.5s\n", (unsigned)snap.party[0].totalXp, snap.party[0].nickname.data());

    // Page turns without an open session earn nothing.
    g->service.onSuccessfulPageTurn(5000);
    CHECK(g->service.sessionCreditedSeconds() == 0);
  }

  // The IV/EV file cannot be read for a while: the saved IVs are never replaced by a stand-in roll.
  {
    const IvEvEntry saved = std::make_unique<Game>()->service.ensureIvEv(1);
    CHECK(saved.recordId == 1);
    const std::string slots[] = {root + "/.inkdesk/pokemon/pokemon-ivev-a.bin", root + "/.inkdesk/pokemon/pokemon-ivev-b.bin"};
    for (const std::string& p : slots) chmod(p.c_str(), 0);
    FILE* probe = std::fopen(slots[0].c_str(), "rb");
    const bool unreadable = probe == nullptr;  // root reads anyway: then there is nothing to test
    if (probe) std::fclose(probe);
    auto g = std::make_unique<Game>();
    const IvEvEntry standIn = g->service.ensureIvEv(1);
    CHECK(g->service.ensureIvEv(1).iv == standIn.iv);  // the same stand-in each time, no flicker
    g->service.awardBattleXp(1, 5, true, 16);           // an EV gain while unreadable must not write
    // No battle entry yet: one created now would store a full HP worked out from the stand-in IVs.
    const std::string battleFiles = "'" + root + "/.inkdesk/pokemon/pokemon-battle-a.bin' '" + root +
                                    "/.inkdesk/pokemon/pokemon-battle-b.bin' '" + root + "/.inkdesk/pokemon/pokemon-battle.bin'";
    CHECK(std::system(("rm -f " + battleFiles).c_str()) == 0);
    auto fresh = std::make_unique<Game>();
    BattleRecordEntry entry{};
    if (unreadable) CHECK(fresh->service.loadBattleEntry(1, entry) == ServiceStatus::StorageError);
    for (const std::string& p : slots) chmod(p.c_str(), 0644);
    CHECK(fresh->service.loadBattleEntry(1, entry) == ServiceStatus::Ok);
    PokemonRecord rec{};
    CHECK(fresh->service.readRecord(1, rec) == ServiceStatus::Ok);
    const BaseStats* base = baseStatsFor(rec.speciesId);
    constexpr size_t hp = static_cast<size_t>(StatIndex::Hp);
    CHECK(base && entry.currentHp == battleMaxHp(base->hp, levelForXp(rec.totalXp), saved.iv[hp], saved.ev[hp]));
    CHECK(g->service.ensureIvEv(1).iv == saved.iv);
    CHECK(std::make_unique<Game>()->service.ensureIvEv(1).iv == saved.iv);
    std::printf("unreadable IV/EV file: saved IVs kept%s\n", unreadable ? "" : " (not tested: running as root)");
  }

  // The first-companion screen: each starter, named by its species, with a
  // gender rolled by the species' real ratio.
  for (uint16_t id : {1, 4, 7}) {
    CHECK(std::system(("rm -rf '" + root + "/.inkdesk' && mkdir -p '" + root + "'").c_str()) == 0);
    auto g = std::make_unique<Game>();
    const SpeciesData* sp = speciesData(id);
    Gender gender = Gender::Unknown;
    CHECK(chooseGenderForSpecies(id, RandomSource{nullptr, rngBelow}, gender));
    CHECK(g->service.createStarter(id, gender, sp->name) == ServiceStatus::Ok);
    PokemonSnapshot snap{};
    CHECK(g->service.loadSnapshot(snap) == ServiceStatus::Ok);
    CHECK(snap.party[0].speciesId == id && snap.partyCount == 1);
    std::printf("starter %u %s gender=%d level=%u\n", (unsigned)id, sp->name, (int)gender,
                (unsigned)levelForXp(snap.party[0].totalXp));
  }

  // "Dùng tên loài" saves no nickname: the record shows the species, and still does after evolving.
  {
    CHECK(std::system(("rm -rf '" + root + "/.inkdesk' && mkdir -p '" + root + "'").c_str()) == 0);
    auto g = std::make_unique<Game>();
    CHECK(g->service.createStarter(25, Gender::Male, "") == ServiceStatus::Ok);
    PokemonSnapshot snap{};
    CHECK(g->service.loadSnapshot(snap) == ServiceStatus::Ok);
    CHECK(snap.party[0].nickname[0] == '\0');
    std::printf("starter without nickname: ok\n");

    // Reset right after the stores were dropped (a remount, a failed import): it must still work.
    g->service.invalidateStores();
    CHECK(g->service.reset() == ServiceStatus::Ok);
    CHECK(g->service.loadSnapshot(snap) == ServiceStatus::Empty);
    std::printf("reset after invalidateStores: ok\n");
  }

  std::printf("pokemon_service host test OK\n");
  return 0;
}
