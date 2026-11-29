// Host test of the save file on the card: export, reset, import, same save back;
// a broken file is refused and leaves the save alone.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "HalStorage.h"
#include "PokemonDevice.h"

using namespace pokemon;

#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                               \
    }                                                             \
  } while (0)

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : "/tmp/pokemon_transfer_test";
  CHECK(std::system(("rm -rf '" + root + "' && mkdir -p '" + root + "'").c_str()) == 0);
  initPokemonStorage(root.c_str());
  PokemonService& g = devicePokemonService();

  uint32_t bytes = 0;
  CHECK(!exportSaveBundle("/pokemon-save.bin", bytes)); // nothing to export yet
  CHECK(g.createStarter(7, Gender::Female, "Rùa") == ServiceStatus::Ok);
  CHECK(g.creditMinutes(90, 20));
  PokemonSnapshot before{};
  CHECK(g.loadSnapshot(before) == ServiceStatus::Ok);

  // A slot cut to 0 bytes by a power cut (here the Hall of Fame's, written once
  // in a game) holds nothing: it must not make the whole export fail.
  {
    FILE* f = std::fopen((root + "/.inkdesk/pokemon/pokemon-hof-a.bin").c_str(), "wb");
    CHECK(f);
    std::fclose(f);
  }
  CHECK(exportSaveBundle("/pokemon-save.bin", bytes));
  std::printf("exported %u bytes\n", (unsigned)bytes);
  CHECK(bytes > 400);

  // A broken file: refused, the save is untouched.
  {
    FILE* f = std::fopen((root + "/broken.bin").c_str(), "wb");
    std::fputs("not a save bundle at all", f);
    std::fclose(f);
    const ImportResult r = importSaveBundle("/broken.bin");
    std::printf("broken file -> %d\n", (int)r);
    CHECK(r == ImportResult::Corrupt || r == ImportResult::Unsupported);
    PokemonSnapshot still{};
    CHECK(g.loadSnapshot(still) == ServiceStatus::Ok && still.party[0].speciesId == 7);
  }

  CHECK(g.reset() == ServiceStatus::Ok);
  PokemonSnapshot empty{};
  CHECK(g.loadSnapshot(empty) == ServiceStatus::Empty);

  CHECK(importSaveBundle("/pokemon-save.bin") == ImportResult::Ok);
  PokemonSnapshot after{};
  CHECK(g.loadSnapshot(after) == ServiceStatus::Ok);
  CHECK(after.party[0].speciesId == 7);
  CHECK(after.party[0].totalXp == before.party[0].totalXp);
  CHECK(after.state.lifetimeMinutes == before.state.lifetimeMinutes);
  CHECK(std::string(after.party[0].nickname.data()) == "Rùa");
  CHECK(importSaveBundle("/missing.bin") == ImportResult::Missing);
  std::printf("import: %s, xp %u, %u minutes\n", after.party[0].nickname.data(), (unsigned)after.party[0].totalXp,
              (unsigned)after.state.lifetimeMinutes);

  std::printf("pokemon_transfer host test OK\n");
  return 0;
}
