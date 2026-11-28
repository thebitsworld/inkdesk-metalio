#include "PokemonDevice.h"

#include <HalStorage.h>

#include "PokemonSaveTransfer.h"

#ifdef ESP_PLATFORM
#include "esp_random.h"
#else
#include <cstdlib>
static uint32_t esp_random() { return static_cast<uint32_t>(std::rand()) * 2654435761u; }
#endif

namespace pokemon {
namespace {

uint32_t deviceRandomBelow(void*, const uint32_t upperExclusive) {
  if (upperExclusive == 0) return 0;
  // Multiply-shift: uniform enough for game odds, no division.
  return static_cast<uint32_t>((static_cast<uint64_t>(esp_random()) * upperExclusive) >> 32);
}

}  // namespace

void initPokemonStorage(const char* sdRoot) {
  storage::setRoot(sdRoot);
  [[maybe_unused]] const bool recovered = save_transfer::applyPendingSaveTransfer();
  // A remount (USB export done, a card put back) may bring other files: read them again.
  devicePokemonService().invalidateStores();
}

bool rollGenderFor(uint16_t speciesId, Gender& gender) {
    return chooseGenderForSpecies(speciesId, RandomSource{nullptr, deviceRandomBelow}, gender);
}

PokemonService& devicePokemonService() {
  static PokemonStore store;
  static PokemonBattleStore battleStore;
  // The IV/EV store is about 15 KB: heap, not .bss.
  static auto& ivEvStore = *new PokemonIvEvStore();
  static PokemonHallOfFameStore hallOfFameStore;
  static auto& service =
      *new PokemonService(store, battleStore, ivEvStore, hallOfFameStore, {nullptr, deviceRandomBelow});
  return service;
}

}  // namespace pokemon
