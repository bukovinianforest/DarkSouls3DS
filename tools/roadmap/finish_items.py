"""Items, speaking characters, the shared player folder and what is out of view: the last steps after the maps.

    python tools/roadmap/finish_items.py --game-dir <DSR> --data <data root> --tex3ds <tex3ds> --work <dir>

1. items/catalog.dsi and items/details.dsi: the item catalogue and the item lots of the whole game.
2. maps/m10_01_00_00: the blacksmith (model, talk.dtk, voices), unless the map has a roster of its people: then its
   files name everybody who speaks there, and this step would leave only the blacksmith.
3. chars/c0000: the player's files once for all maps (dsconv.shared_player).
4. The enemies' clips of a blow that bounces off a shield (dsconv.gameplay.bounce_clips).
5. sight.dss and clusters.dct of every map with an encounter roster: the walls nobody sees through and the bounds of
   small runs of triangles (dsconv.map_sight, dsconv.map_clusters). They belong to the finished collision.dsc and
   scene.dsm, so dsconv.map_seams has to run before. About a minute and up to 0.5 GB of memory for a map.

Every step may run again on its own result. The output holds game text and stays local.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

CONVERTER = Path(__file__).resolve().parents[1] / "asset_converter"
TALKER_MAPS = ("m10_01_00_00",)     # hand-written modules with characters that speak by talk scripts


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="the last steps after the maps")
    for name in ("game-dir", "data", "tex3ds", "work"):
        ap.add_argument("--" + name, type=lambda text: Path(text).resolve(), required=True)
    a = ap.parse_args(argv)
    env = {k: v for k, v in os.environ.items() if k != "PYTHONPATH"}

    def module(name: str, *args: object) -> None:
        print(f"== {name}", flush=True)
        subprocess.run([sys.executable, "-m", f"dsconv.{name}", *map(str, args)], cwd=CONVERTER, env=env, check=True)

    module("gameplay.item_catalog", "--game-dir", a.game_dir, "--out", a.data / "items")
    for map_id in TALKER_MAPS:
        if (a.data / "maps" / map_id / "encounters.dse").exists():
            continue        # the map's own people were written already, the blacksmith among them
        module("gameplay.talkers", "--game-dir", a.game_dir, "--map-dir", a.data / "maps" / map_id,
               "--cache", a.work / "cache", "--tex3ds", a.tex3ds)
    module("shared_player", a.data)
    maps = sorted(p.parent.name for p in (a.data / "maps").glob("*/encounters.dse"))
    if maps:
        module("gameplay.bounce_clips", "--game-dir", a.game_dir, "--tex3ds", a.tex3ds, "--cache", a.work / "cache",
               *(part for m in maps for part in ("--map-dir", a.data / "maps" / m)))
        module("map_sight", "--maps-dir", a.data / "maps", "--map", *maps)
        module("map_clusters", "--maps-dir", a.data / "maps", "--map", *maps)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
