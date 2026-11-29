#include "PokemonDevice.h"

#include <HalStorage.h>

#include <string>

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

bool exportSaveBundle(const char* path, uint32_t& bytes) {
  bytes = 0;
  if (!save_transfer::hasLocalSave()) return false;
  save_transfer::BundleSource source;
  if (!source.open()) return false;
  const std::string tmp = std::string(path) + ".part";
  FsFile out = Storage.open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
  bool ok = static_cast<bool>(out);
  uint8_t buf[512];
  while (ok) {
    const int n = source.read(buf, sizeof(buf));
    if (n < 0) ok = false;
    if (n <= 0) break;
    ok = out.write(buf, static_cast<size_t>(n)) == static_cast<size_t>(n);
    bytes += static_cast<uint32_t>(n);
  }
  source.close();
  ok = ok && out.sync();
  ok = out.close() && ok;
  if (ok) ok = (!Storage.exists(path) || Storage.remove(path)) && Storage.rename(tmp.c_str(), path);
  if (!ok) Storage.remove(tmp.c_str());
  return ok;
}

ImportResult importSaveBundle(const char* path) {
  if (!Storage.exists(path)) return ImportResult::Missing;
  // Copy the file to the game's staging place, where its own checks and installer take over.
  FsFile in = Storage.open(path, O_RDONLY);
  if (!in || !Storage.ensureDirectoryExists("/.inkdesk/pokemon")) return ImportResult::StorageError;
  // No bundle is this big: refuse before copying (a wrong multi-GB file would fill the card and hang the UI).
  if (in.fileSize64() > SAVE_BUNDLE_MAX_TOTAL_BYTES) return ImportResult::Corrupt;
  save_transfer::discardStagedBundle();
  FsFile out = Storage.open(save_transfer::STAGING_PATH, O_WRONLY | O_CREAT | O_TRUNC);
  bool ok = static_cast<bool>(out);
  uint8_t buf[512];
  while (ok) {
    const int n = in.read(buf, sizeof(buf));
    if (n < 0) ok = false;
    if (n <= 0) break;
    ok = out.write(buf, static_cast<size_t>(n)) == static_cast<size_t>(n);
  }
  in.close();
  ok = ok && out.sync();
  ok = out.close() && ok;
  if (!ok) {
    save_transfer::discardStagedBundle();
    return ImportResult::StorageError;
  }
  SaveBundleHeader header{};
  switch (save_transfer::verifyStagedBundle(header)) {
    case save_transfer::VerifyResult::Ok: break;
    case save_transfer::VerifyResult::UnsupportedVersion:
      save_transfer::discardStagedBundle();
      return ImportResult::Unsupported;
    case save_transfer::VerifyResult::Corrupt:
      save_transfer::discardStagedBundle();
      return ImportResult::Corrupt;
    case save_transfer::VerifyResult::ReadError:
      save_transfer::discardStagedBundle();
      return ImportResult::StorageError;
  }
  const bool installed = save_transfer::commitStagedBundle() && save_transfer::applyPendingSaveTransfer();
  // Whatever got installed (all, or part: the next mount finishes the journal), read the card again.
  devicePokemonService().invalidateStores();
  return installed ? ImportResult::Ok : ImportResult::StorageError;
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
