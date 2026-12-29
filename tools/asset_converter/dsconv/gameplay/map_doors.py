"""The doors of Firelink that the first conversion of the map leaves out.

o1465_0000 (the lift room of New Londo, ObjAct 11020120) was drawn as a piece of the scenery and blocked nobody: its
physics is a hull for the whole doorway beside the box of the leaf, so object_collision.classify did not take it for a
door. o1308 (the aqueduct, EMEVD 11010101 and 11010102) is an object of the Burg's MSB but stands on the floor of
Firelink, where nothing showed it. Both become animated doors with a solid leaf.

Runs in place on <converted>/maps/m10_02_00_00, after `breakables` (its table is bound to the scene and the collision).

    python -m dsconv.gameplay.map_doors --game-dir <game> --map-dir <maps>/m10_02_00_00 --cache <dir> --tex3ds <tex3ds>
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from .. import animated_objects as objects, breakable_pack as BP, formats as F, map_seams, object_collision as OC, textures
from ..bvh import build_bvh
from ..breakable_collision import intact_physics
from ..gameparam import scan_gameparam
from ..object_barrier_overlay import append_barriers
from ..pipeline import _draw_groups
from ..profiles import PROFILES
from ..gamedir import detect_game, find_map_sources, map_file
from ..validate import validate_bvh_bytes, validate_character_bytes
from . import parish_gate

FIRELINK, BURG = "m10_02_00_00", "m10_01_00_00"
LIFT_ROOM = ("o1465_0000", 1021465, "o1465_00")         # part, entity, the rigid body of its leaf
AQUEDUCT = ("o1308", 1011320, None)
AQUEDUCT_FLOORS = ("h0030B2_0000", "h0031B2_0000")      # the floors of Firelink that meet under it


def floor_groups(collision: bytes) -> list[int]:
    """Draw groups for the aqueduct door: whatever the floors on both of its sides show."""
    rows = {r[0].split(b"\0")[0].decode(): r for r in F.read_collision(collision).section("CPRT", F.COLL_PART)}
    missing = [n for n in AQUEDUCT_FLOORS if n not in rows]
    if missing:
        raise ValueError(f"{FIRELINK}: no floor {missing}")
    return [a | b for a, b in zip(*(rows[n][1:5] for n in AQUEDUCT_FLOORS))]


def _library(game: Path, map_id: str) -> textures.TextureLibrary:
    library, sources = textures.TextureLibrary(), find_map_sources(detect_game(game), map_id)
    for path in sources.tpf_binders:
        library.add_binder(path)
    for path in sources.loose_tpfs:
        library.add_loose_tpf(path)
    return library


def export(game: Path, map_dir: Path, cache: Path, tex3ds: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    from .. import character
    collision = (map_dir / "collision.dsc").read_bytes()
    converter, rows = textures.Tex3dsConverter(tex3ds, cache, 4), scan_gameparam(game)[0]["ObjActParam"].rows
    physics, leaves, report = {}, [], {}
    for map_id, (name, entity, leaf), groups in ((FIRELINK, LIFT_ROOM, None), (BURG, AQUEDUCT, floor_groups(collision))):
        msb = MSB.from_path(game / map_file(map_id))
        part, = [p for p in msb.objects if p.name == name and p.entity_id == entity and objects.yaw_only(p)]
        model, library = part.model.name, _library(game, map_id)
        binders = objects.load_object_binders(game / "obj", model)
        opening, clips = objects.find_open_clip(binders.anibnd)
        action, reason = objects.object_action(binders, rows, opening)
        if action is None:
            raise ValueError(f"{model}: {reason}")

        def texture(stem):
            source = library.get(stem)
            return source.loader() if source else None

        dest = map_dir / "objs" / model
        result = character.convert_character(None, model, [objects.instance(part, groups or _draw_groups(part))], dest,
                                             converter, PROFILES["low"], tuple(sorted(clips)), binders=binders,
                                             texture_source=texture, texel_scale=1.0, obj_action=action)
        problems = validate_character_bytes((dest / f"{model}.dsa").read_bytes(), dest)["errors"]
        if problems or result.stats["skipped_meshes"]:
            raise ValueError(f"{model}: {problems} {result.stats['skipped_meshes']}")
        solid = OC.object_collision_from_physics(name, model, F.COLL_PART_OBJECT | F.COLL_PART_DOOR,
                                                 intact_physics(game / "obj", model, physics), part,
                                                 bodies=None if leaf is None else lambda body, leaf=leaf: body == leaf)
        leaves.append(solid)
        report[name] = dict(entity=entity, triangles=result.stats["triangles"], solid=len(solid.faces),
                            lowest=solid.vertices.min(0).round(3).tolist(), highest=solid.vertices.max(0).round(3).tolist())
    scene = (map_dir / "scene.dsm").read_bytes()
    files = {"scene.dsm": parish_gate.replace_static_draws(scene, {LIFT_ROOM[0]: LIFT_ROOM[1]}),
             "collision.dsc": append_barriers(collision, leaves)}
    bvh, _ = build_bvh(files["collision.dsc"], BP.BVH_LEAF_SIZE.get(FIRELINK, 4))
    files["collision.bvh"], _ = BP.sweep_moving_parts(files["collision.dsc"], bvh, map_dir)
    problems = validate_bvh_bytes(files["collision.bvh"], files["collision.dsc"])["errors"]
    if problems:
        raise ValueError(f"{FIRELINK}: {problems[:5]}")
    props = map_dir / "breakables.dbk"
    if props.is_file():
        files["breakables.dbk"] = BP.rebind(props.read_bytes(), (scene, files["scene.dsm"]), (collision, files["collision.dsc"]))
    for name, data in files.items():
        map_seams.store(map_dir / name, data)
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game-dir", "map-dir", "cache", "tex3ds"):
        ap.add_argument(f"--{name}", type=Path, required=True)
    a = ap.parse_args(argv)
    print(json.dumps(export(a.game_dir, a.map_dir, a.cache, a.tex3ds)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
