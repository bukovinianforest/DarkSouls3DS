"""The Undead Burg kick-down ladder object o1208, as gameplay.world_resources converted it.

world_resources also appends the player kick-down clip 8005 to the Burg c0000; the player-base
port already has that clip, so this port runs only the object part of that module.
Writes <out>/maps/m10_01_00_00/objs/o1208/{o1208.dsa, *.t3x}.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

BURG = "m10_01_00_00"
LADDER_ENTITY = 1011149


def build(game: Path, out: Path, cache: Path, tex3ds: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB

    from dsconv import animated_objects as A, character as C, textures as T
    from dsconv.pipeline import _draw_groups
    from dsconv.profiles import PROFILES
    from dsconv.validate import validate_character_bytes

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    msb = MSB.from_path(game / "map" / "MapStudio" / f"{BURG}.msb")
    parts = [p for p in msb.objects if p.entity_id == LADDER_ENTITY]
    if len(parts) != 1 or parts[0].model.name != "o1208" or not A.yaw_only(parts[0]):
        raise ValueError("unreviewed shortcut instance")
    binders = A.load_object_binders(game / "obj", "o1208")
    _, clips = A.find_open_clip(binders.anibnd)
    if 0 not in clips or clips[0]["duration"] != 2.0 or clips[0]["move_m"] < 5:
        raise ValueError("source ladder motion changed")
    library = T.TextureLibrary()
    for path in sorted((game / "map" / "m10").glob("*.tpfbhd")):
        library.add_binder(path)
    for path in sorted((game / "map" / "m10").glob("*.tpf.dcx")):
        library.add_loose_tpf(path)
    binders.game_root = game
    prop = out / "maps" / BURG / "objs" / "o1208"
    converted = C.convert_character(None, "o1208", [A.instance(parts[0], _draw_groups(parts[0]))], prop,
                                    T.Tex3dsConverter(tex3ds, cache / "textures", 3), PROFILES["low"], (0,),
                                    binders=binders,
                                    texture_source=lambda n: library.get(n).loader() if library.get(n) else None)
    valid = validate_character_bytes((prop / "o1208.dsa").read_bytes(), prop)
    if valid["errors"] or converted.stats["skipped_meshes"]:
        raise ValueError(valid)
    return {"o1208": sorted(p.name for p in prop.iterdir())}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "out", "cache", "tex3ds"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(build(args.game, args.out, args.cache, args.tex3ds), sort_keys=True))


if __name__ == "__main__":
    main()
