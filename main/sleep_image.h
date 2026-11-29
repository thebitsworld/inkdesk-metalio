#pragma once

// Pictures for the power-off (and standby) screen, as on the X4's sleep
// screens: JPEG, PNG or BMP files in a card folder the owner chooses
// (Settings::SleepDir, "/sleep" by default). One is chosen in Settings (its
// file name is kept, Settings::SleepImage) or one is picked at random each
// time. A picture is scaled down to fit (never up), dithered to the panel's
// 16 grays and drawn centred.

#include <string>
#include <vector>

#include "metalio_bsp.h"

namespace sleep_image {

/** `name` is a picture the off screen can show (.jpg, .jpeg, .png, .bmp; not a hidden file). */
bool IsPictureName(const std::string& name);

/** Full path of a card folder ("/sleep" → "<mount>/sleep", "/" → "<mount>"). */
std::string FullPath(const std::string& dir);

/** Picture file names (no folder) in card folder `dir`, sorted; empty without a card or folder. */
std::vector<std::string> ListIn(const std::string& dir);
/** ListIn(the chosen folder). */
std::vector<std::string> List();

/** Sub-folder names of card folder `dir`, sorted (hidden ones left out). */
std::vector<std::string> Folders(const std::string& dir);

/**
 * The picture to show from the chosen folder: `chosen` when it is still
 * there, else (or with `random`) one of List() at random. "" when none.
 */
std::string Pick(bool random, const std::string& chosen);

/**
 * Draw `name` of the chosen folder scaled to fit x, y, w, h and centred in
 * it (the area is filled white first). No refresh. False when it could not
 * be read or decoded.
 */
bool Draw(const std::string& name, int x, int y, int w, int h);

} // namespace sleep_image
