#pragma once

// The game's artwork: 1-bit BMP files in /pokemon/ on the card (the game's
// xteink-pokemon-sd-card-assets.zip, copied to the card's root as it is).
// Only what inkdesk draws: the 120 x 90 "hero" pictures.

#include <cstdint>
#include <string>
#include <vector>

namespace pokemon_art {

struct Bitmap {
    int w = 0, h = 0;
    std::vector<uint8_t> black; // w * h, top row first: 1 black, 0 white
};

/** Load a 1-bit uncompressed BMP; false (with *error) if absent or not one. */
bool LoadBmp(const std::string& path, Bitmap* out, const char** error = nullptr);

/** "<card>/pokemon/heroes/004.bmp" */
std::string HeroPath(uint16_t species);
/** "<card>/pokemon/sprites/004.bmp": the 40 x 30 icon. */
std::string SpritePath(uint16_t species);
/** "<card>/pokemon/heroes/back/004.bmp": the picture seen from behind (the player's side in a battle). */
std::string BackPath(uint16_t species);
/** "<card>/pokemon/badges/03.bmp": gym badge 1..8. */
std::string BadgePath(int gym);
/** "<card>/pokemon/trainers/03.bmp": the portrait of gym leader / Elite Four member 1..13. */
std::string TrainerPath(int gym);
/** "<card>/pokemon/trainers/classes/03.bmp": a road trainer class 1..12. */
std::string ClassPath(int trainer_class);

/** DrawHero for any picture file. */
/** `transparent`: only the black pixels are drawn (an effect over a picture). */
bool DrawFile(const std::string& path, int x, int y, int w, int h, int max_scale = 5, bool transparent = false);

/**
 * Draw `bm` with its top-left at x, y, every pixel `scale` px square: white
 * pixels too (a white box), black ones in `ink`.
 */
void Draw(const Bitmap& bm, int x, int y, int scale, uint8_t ink = 0);

/** The smallest rectangle holding every black pixel; false for an empty picture. */
bool BlackBounds(const Bitmap& bm, int* x, int* y, int* w, int* h);

/**
 * The hero of `species` drawn as large as a whole-number scale (at most
 * `max_scale`) lets it fit the box x, y, w, h, with the picture's white
 * margins cut off, centred in the box. False (nothing drawn) if the file is
 * not on the card.
 */
bool DrawHero(uint16_t species, int x, int y, int w, int h, int max_scale = 5);

/** Whether a picture file is there (the card may lack the game's artwork). */
bool FileExists(const std::string& path);

} // namespace pokemon_art
