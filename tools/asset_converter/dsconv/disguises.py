"""The object the player looks like under Chameleon: maps/<map>/disguise/disguise.dsa, a model of its own per map.

The effect's SpEffectVfxParam row 95 has addMapAreaBlockOffset: the native code turns effect 1 into 1001 + (area - 10) * 100
+ block * 10, and that effect shows the model s0<3100 + (area - 10) * 10 + block>.flver of the area's effect binders. Its
textures are the map's. Written as a character file with one clip of one frame, the bind pose; a zone (map_zones) has the
model of its map. Without the file the runtime draws the player as under Hidden Body.

    python -m dsconv.disguises <game folder> <bundle>/maps <map id> ... [--tex3ds PATH] [--cache DIR]
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path
from types import SimpleNamespace

from .map_zones import base_map

NAME = "disguise"
MIN_TEXTURE_PX = 64      # it stands where the player stands: always near


def model_id(map_id: str) -> int:
    map_id = base_map(map_id)
    area, block = int(map_id[1:3]), int(map_id[4:6])
    return 3100 + (area - 10) * 10 + block


def source_model(game_root: Path, map_id: str):
    """(FLVER bytes, the binder's TPFs) or None when the game has no such model."""
    from soulstruct.containers import TPF, Binder
    want = f"s{model_id(map_id):05d}.flver"
    for name in (base_map(map_id)[:6], map_id[:3]):
        path = Path(game_root) / "sfx" / f"FRPG_SfxBnd_{name}.ffxbnd.dcx"
        if not path.is_file():
            continue
        entries = Binder.from_path(path).entries
        flver = next((e for e in entries if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == want), None)
        if flver is not None:
            return bytes(flver.data), [TPF.from_bytes(e.data) for e in entries if e.name.lower().endswith(".tpf")]
    return None


def convert_disguise(game_root: Path, map_id: str, map_dir: Path, tex_conv, profile, texture_source) -> dict | None:
    """Write <map_dir>/disguise/ and return the converter's stats; None when the map has no model.
    `texture_source(stem)` -> DDS bytes or None: the map's own textures."""
    from . import character as CH
    source = source_model(game_root, map_id)
    if source is None:
        return None
    binders = SimpleNamespace(flver=source[0], anibnd=SimpleNamespace(entries=[]), tpfs=source[1], game_root=Path(game_root))
    result = CH.convert_character(None, NAME, [], Path(map_dir) / NAME, tex_conv, profile, (), binders=binders,
                                  texture_source=texture_source, texel_scale=1.0, bind_pose_clip=True,
                                  min_texture_px=MIN_TEXTURE_PX, simplify=(profile.simplify_error_m, profile.simplify_min_ratio))
    if result.stats["skipped_meshes"]:
        raise ValueError(f"{map_id}: disguise meshes skipped: {result.stats['skipped_meshes']}")
    return result.stats


def main(argv=None) -> int:
    from . import textures as T
    from .gamedir import detect_game, find_map_sources, resolve_map_id
    from .profiles import PROFILES
    from .validate import validate_character_bytes
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("game", type=Path)
    parser.add_argument("maps", type=Path, help="the bundle's maps folder")
    parser.add_argument("map_ids", nargs="+")
    parser.add_argument("--tex3ds", type=Path, default=Path("/opt/devkitpro/tools/bin/tex3ds"))
    parser.add_argument("--cache", type=Path, default=Path("build/disguise-textures"))
    args = parser.parse_args(argv)
    game = detect_game(args.game)
    failed = 0
    for name in args.map_ids:
        map_id = resolve_map_id(name)
        src, lib = find_map_sources(game, base_map(map_id)), T.TextureLibrary()
        for path in src.tpf_binders:
            lib.add_binder(path)
        for path in src.loose_tpfs:
            lib.add_loose_tpf(path)

        def texture(stem, lib=lib):
            found = lib.get(stem)
            return found.loader() if found is not None else None

        out = args.maps / map_id
        stats = convert_disguise(game.root, map_id, out, T.Tex3dsConverter(args.tex3ds, args.cache), PROFILES["low"], texture)
        if stats is None:
            print(f"{map_id}: no model")
            continue
        path = out / NAME / f"{NAME}.dsa"
        errors = validate_character_bytes(path.read_bytes(), path.parent)["errors"]
        failed += bool(errors)
        print(f"{map_id}: s{model_id(map_id):05d} {path.stat().st_size} bytes, triangles {stats.get('triangles')}, "
              f"textures {stats.get('textures')}, errors {errors}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
