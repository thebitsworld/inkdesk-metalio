#pragma once
// The one PokemonService of the device (what the game's devicePokemonService()
// was). Needs the SD card mounted.

#include "PokemonService.h"

namespace pokemon {

/**
 * Point the stores at the card ("/sd") and finish a save transfer that was
 * cut off, and drop whatever was read from a card before. Call after every mount
 * (boot, a card put in, the end of a USB export).
 */
void initPokemonStorage(const char* sdRoot);

/** The service (created on first use). Hardware random numbers. */
PokemonService& devicePokemonService();

/** A gender for a new Pokémon of `speciesId`, by the species' real ratio (hardware random). */
bool rollGenderFor(uint16_t speciesId, Gender& gender);

/**
 * The whole save as one file (the game's save bundle, as its devices send it
 * to each other) at `path` on the card ("/pokemon-save.bin"). The save stays.
 * False when there is no save or the card would not take the file.
 */
bool exportSaveBundle(const char* path, uint32_t& bytes);

enum class ImportResult : uint8_t { Ok, Missing, Corrupt, Unsupported, StorageError };
/**
 * Install the bundle at `path` in place of the save on the card; the old save
 * goes to /.inkdesk/pokemon/pokemon-backup. The stores read the card again.
 */
ImportResult importSaveBundle(const char* path);

}  // namespace pokemon
