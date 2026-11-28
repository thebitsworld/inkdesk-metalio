# pokemon_store

The Pokemon save files on the SD card, from xteink-pokemon-game
(`src/pokemon/Pokemon*Store.*`, MIT, commit in `SOURCE_COMMIT`). The store logic
(A/B snapshots, CRC, copy-forward of records) is the game's own and runs
unchanged; only its file layer is replaced.

| Part | Change from the game |
| --- | --- |
| `src/Pokemon{,Battle,IvEv,Moveset,HallOfFame}Store.*` | save directory `/.crosspoint` -> `/.inkdesk/pokemon` (a `sed`, nothing else) |
| `include/HalStorage.h`, `src/hal_storage.cpp` | `FsFile` / `Storage` on stdio: `open`, `exists`, `remove`, `rename`, `ensureDirectoryExists`, `read`, `write`, `seek`, `fileSize64`, `sync` |
| `include/Logging.h` | `LOG_ERR/INF/DBG` on `esp_log` (printf on the PC) |

Files, under `/sd/.inkdesk/pokemon/`: `pokemon-{a,b}.bin` (party, Pokedex, records),
`pokemon-battle-{a,b}.bin`, `pokemon-ivev-{a,b}.bin`, `pokemon-moves-{a,b}.bin`,
`pokemon-hof-{a,b}.bin`. Each write goes to the slot that is not active, is
verified, then becomes the active one, so a power cut leaves the previous save.

## Use

```cpp
pokemon::storage::setRoot("/sd");      // once, after the card is mounted
pokemon::PokemonStore store;
switch (store.begin()) { /* Empty: new game; Ready; Corrupt; Unsupported */ }
```

`rename()` does not replace an existing file, like FAT: remove first.
One store object per file set; no locking, call from one task (the UI task).

## Service and device glue

`PokemonService.*` (stores + rules + reading tracker) and `PokemonSaveTransfer.*`
are the game's, unchanged but for the save directory. The game's Arduino
singleton is switched off (`POKEMON_SERVICE_HOST_TEST`, set publicly by the
CMake file) and replaced by `src/device_service.cpp`:

```cpp
#include "PokemonDevice.h"
pokemon::initPokemonStorage("/sd");              // after the card is mounted (MountSd() does it)
pokemon::PokemonService& g = pokemon::devicePokemonService();   // esp_random() for the odds
```

Reader hook (`main/app_main.cc`, `TrackReading()`): session begins when a book
comes on screen, each page turn calls `onSuccessfulPageTurn`, `checkpointIfDue`
runs every poll, `flushOnExit` on leaving the book and before standby.
`ReaderView::ProgressPercent()` feeds the book position (encounter rarity).
Without a save (no starter yet) `beginReadingSession()` is false and nothing is
credited: the game is dormant until `createStarter()` is called by a UI.

## The save as one file

`exportSaveBundle("/pokemon-save.bin", bytes)` writes the whole save as the
game's save bundle (the format its devices send each other); the save stays.
`importSaveBundle(path)` checks a bundle with the game's own verifier and
installs it in place of the save, keeping the old one in
`/.inkdesk/pokemon/pokemon-backup`. The app offers both in Pokémon ›
Thẻ huấn luyện viên › Cài đặt, so a save travels between devices on the card
(USB or the Wi-Fi file transfer).

## Test on the PC

```bash
bash components/pokemon_store/tests/host_build.sh
```

`transfer_test`: export, a broken file refused, reset, import, the same save back.
`store_test`: empty card, reload after a "reboot", second commit to the other
slot, a flipped byte in either slot (the other is used), both slots cut short
(reported `Corrupt`, no crash). `service_test`: starter, 20 minutes of page
turns credit XP, state survives new objects, turns without a session earn nothing.
