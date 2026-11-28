#!/usr/bin/env python3
"""Generate the Pokemon *.generated.h tables from data/*.csv.

Usage: gen_headers.py <output_dir>

Mirrors scripts/generate_pokemon_*_build.py of xteink-pokemon-game, without
PlatformIO. Files are only rewritten when their content changes, so the build
does not recompile needlessly.
"""
import runpy
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = HERE.parent / "data"


def run(name):
    return runpy.run_path(str(HERE / name))


def main(out_dir):
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)

    g = run("generate_pokemon_stats.py")
    jobs = {"PokemonStats.generated.h": g["generate"](g["load_stats"](DATA / "pokemon-stats.csv"))}

    g = run("generate_pokemon_moves.py")
    jobs["PokemonMoves.generated.h"] = g["generate"](g["load_moves"](DATA / "pokemon-moves.csv"))

    g = run("generate_pokemon_learnsets.py")
    jobs["PokemonLearnsets.generated.h"] = g["generate"](
        g["load_learnsets"](DATA / "pokemon-learnsets.csv"), g["load_tmhm"](DATA / "pokemon-tmhm.csv"))

    g = run("generate_pokemon_gyms.py")
    jobs["PokemonGyms.generated.h"] = g["generate"](g["load_gyms"](DATA / "pokemon-gyms.csv"))

    g = run("generate_pokemon_items.py")
    jobs["PokemonItems.generated.h"] = g["generate"](g["load_items"](DATA / "pokemon-items.csv"))

    g = run("generate_pokemon_v2_species.py")
    jobs["PokemonSpecies.generated.h"] = g["generate"](g["load_species"](DATA / "pokemon-kanto-v2.csv"))

    for name, text in jobs.items():
        path = out / name
        if not path.exists() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8", newline="\n")
    print("generated", len(jobs), "headers in", out)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
