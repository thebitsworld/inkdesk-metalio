# inkdesk simulator

The Pokémon feature and the reader on the PC, before anything is flashed. An
SDL2 window the size of the panel (684 x 1216, shown at 0.62 by default); the
mouse is the finger. The shell around it is minimal (the **Thêm** tab, a reader
on one book, the on-screen keyboard), but what runs inside is the device's own
code: `ExploreView`, `ReaderView`, `PokemonApp`, `PokemonReading`, and the game
with its saves on a directory standing in for the SD card.

## Run

From Windows (needs WSL with WSLg, which Windows 11 has):

```powershell
powershell -ExecutionPolicy Bypass -File tools\sim\run-sim.ps1
```

or from WSL: `bash tools/sim/sim.sh`. The first build takes a minute or two; later
ones rebuild only what changed (objects in `~/.cache/inkdesk-sim`).

One-time setup: SDL2 headers without sudo,

```bash
mkdir -p ~/sdl-dev && cd ~/sdl-dev && apt download libsdl2-dev && dpkg -x libsdl2-dev_*.deb root
```

(`SDL_DEV=<dir>` points elsewhere.) The "card" is `~/pokemon-sim-sd`: copy the
game's `pokemon` folder (the artwork, from the release's
`xteink-pokemon-sd-card-assets.zip`) into it, as on a real card. Saves go to
`~/pokemon-sim-sd/.inkdesk/pokemon`; delete that folder or press **R** to start over.

## In the window

| | |
| --- | --- |
| mouse | touch (tap, drag = swipe, hold) |
| Space / → | next page (touch on the right half), ← previous page |
| Esc / Backspace | BOOT: back one step |
| M | credit 30 minutes of reading at once (what an hour of reading would do) |
| R | reset the save |
| S | save the screen as PGM in the shots folder (`/tmp/inkdesk-sim`) |
| Q | quit |

Tabs at the bottom: **Hôm nay** shows the Pokémon card when it is turned on in the game's settings, **Thư viện** opens the reader (tap right/left half to turn
pages: this feeds the game exactly as on the device), **Thêm** the apps list,
where **Pokémon** is.

Options: `--zoom 0.8`, `--time-scale 60` (one real second = a minute for the
game's clock), `--eink` (flash on clean refreshes), `--seed N` (the same
random numbers each run), `--sd DIR`, `--book FILE`, `--shots DIR`.

## Scripts (no window)

`--script "step; step; ..."` runs the steps and exits; `shot NAME` writes
`<shots>/NAME.png`.

| step | |
| --- | --- |
| `tap X,Y` / `hold X,Y` | a touch at a logical point |
| `swipe X0,Y0,X1,Y1` | a drag |
| `key back` | BOOT |
| `today` / `explore` / `reader` | go to the Hôm nay tab / the Thêm tab / the reader |
| `turns N` | N page turns in the reader, ~45 s of reading apart |
| `minutes N` | credit N minutes of reading now |
| `time MS` | move the game's clock on |
| `reset` | reset the save |
| `shot NAME` | save the screen |
| `fxshots` | from now on, save the screen at every frame of a move effect (`fx01`, `fx02`, ...) |
| `type TEXT` / `cancel` | finish the on-screen keyboard with TEXT, or cancel it |
| `apps` / `app ID` | Thêm › Ứng dụng / open the Lua app ID |
| `ukey NAME` | a key to the app: back, up, down, left, right, confirm, quit (BOOT held) |
| `wait MS` | let MS milliseconds pass (the app's on_update runs) |
| `apperror` | print the app's error, if any |

**Lua apps**: `sim.sh` copies the repository's `apps/` to `<card>/.inkdesk/apps`
(newer files only). In the window the arrow keys and Enter are the app's
keys. Two simulators on one PC can play two-reader games: they talk UDP on
127.0.0.1, ports 47820-47823. `SIM_CACHE=DIR` builds into a cache of its own.

Example: `bash tools/sim/sim.sh --seed 7 --script "explore; tap 300,1040; shot choose"`

## Shaking out bugs

`monkey N` (script step) does N random actions: taps (half of them in the lower
half, where buttons are), swipes, BOOT, reading minutes, page turns, tab
changes, and finishes the keyboard when it is up. It reports how often each
Pokémon screen came up and checks every 250 actions that BOOT leads out of the
game (outside a battle, which is left with Run). `tools/sim/monkey.sh` runs it
under AddressSanitizer and UBSan (`SIM_FLAGS`, built in a separate cache) on
several seeds, each from a fresh card with a starter and some reading:

```bash
STEPS=4000 SEEDS="1 2 3 4" bash tools/sim/monkey.sh
```

A save with more than a starter (a party of two, a level-100 Charmander, a bag
full of items) comes out of the battle test: `bash tools/sim/test_battle.sh`
leaves it at `/tmp/pokemon_battle_host/card/pokemon-save.bin`. Copy it to the
root of a fresh card and the first screen offers **Nhận save từ máy khác**.
