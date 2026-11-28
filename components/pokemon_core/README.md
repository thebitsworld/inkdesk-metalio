# pokemon_core

Game logic of [xteink-pokemon-game](https://github.com/thebitsworld/xteink-pokemon-game)
(`lib/Pokemon`, MIT, commit in `SOURCE_COMMIT`), without any UI or storage.

## What is here

| Path | What |
| --- | --- |
| `src/` | `lib/Pokemon` unchanged, except `PokemonUiLayout.*` (depends on FreeInk, left out) |
| `data/` | CSV tables from `scripts/data/` (species, stats, moves, learnsets, gyms, items) |
| `gen/` | The game's generator scripts plus `gen_headers.py`, which writes the six `Pokemon*.generated.h` files at build time (replaces PlatformIO's `*_build.py`) |
| `tests/` | `host_build.sh` builds the component with g++ on the PC and runs `smoke_test.cpp` (species table, reading credit, save codec round trip) |

Every source and header is guarded by `CROSSINK_ENABLE_POKEMON`; the component
defines it publicly.

## Not here (to write for the Metalio)

- Save storage (`src/pokemon/Pokemon*Store.*` in the game): uses `HalStorage`;
  reimplement on `/sd/...` with `safe_file`.
- UI (`PokemonActivity.cpp`): drawn with FreeInk; reimplement on the BSP
  framebuffer like the reader.
- Hook: `PokemonTracker` / `PokemonTurnVerifier` (here, `src/PokemonTracker.h`)
  take page turns from the reader through a callback.

## Test on the PC

```bash
bash components/pokemon_core/tests/host_build.sh   # needs g++ and python3
```
