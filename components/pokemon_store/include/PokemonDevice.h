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

}  // namespace pokemon
