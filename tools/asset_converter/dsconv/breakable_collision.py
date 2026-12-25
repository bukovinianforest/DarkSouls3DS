"""Collision parts for the intact breakable props of a map (Task 4 of the breakables plan).

Each table entry (breakables.BreakableEntry) gets its own object collision part built from the objbnd's
intact physics (<model>.hkx) with the same shape and transform path as every other object
(object_collision.object_collision_from_physics). Parts carry COLL_PART_OBJECT | COLL_PART_BREAKABLE,
plus COLL_PART_NO_CAMERA when ObjectParam.isCamHit is 0. The runtime removes a part for good when its
prop breaks (CollisionWorld::removePart). Appended after the existing parts like object_barrier_overlay;
every existing record stays byte for byte.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

from . import breakables as B, formats as F, object_collision as OC
from .bvh import build_bvh
from .gamedir import map_file
from .object_barrier_overlay import append_barriers


MAX_HULL_VERTICES = 12   # convex hulls of breakable props are reduced to this many vertices (heap budget)


def part_flags(entry) -> int:
    flags = F.COLL_PART_OBJECT | F.COLL_PART_BREAKABLE
    return flags if entry.flags & B.FLAG_CAM_HIT else flags | F.COLL_PART_NO_CAMERA


def intact_physics(obj_dir: Path, model: str, cache: dict):
    """Parsed hkpPhysicsData of <model>.hkx in the objbnd; raises UnsupportedShape-like ValueError."""
    if model in cache:
        if isinstance(cache[model], Exception):
            raise cache[model]
        return cache[model]
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX
    try:
        path = Path(obj_dir) / f"{model}.objbnd.dcx"
        if not path.exists():
            raise OC.UnsupportedShape("no objbnd")
        binder = Binder.from_path(path)
        hk = next((e for e in binder.entries
                   if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == f"{model.lower()}.hkx"), None)
        if hk is None:
            raise OC.UnsupportedShape("no intact physics")
        cache[model] = HKX.from_bytes(hk.data).root.namedVariants[0].variant
    except Exception as ex:  # one broken objbnd must not abort the map
        cache[model] = ex if isinstance(ex, OC.UnsupportedShape) else OC.UnsupportedShape(f"{type(ex).__name__}: {ex}")
        raise cache[model]
    return cache[model]


def breakable_objects(entries, msb, obj_dir: Path):
    """(objects, object_index_by_entry, reasons): ObjectCollision per entry that has usable intact
    physics; entries without one get index -1 and a reason."""
    parts = {p.name: p for p in msb.objects}
    cache: dict = {}
    objects, index, reasons = [], [], {}
    for i, entry in enumerate(entries):
        try:
            if entry.part_name not in parts:
                raise OC.UnsupportedShape("MSB object not found")
            model = parts[entry.part_name].model.name
            physics = intact_physics(obj_dir, model, cache)
            objects.append(OC.object_collision_from_physics(entry.part_name, model, part_flags(entry), physics,
                                                            parts[entry.part_name], MAX_HULL_VERTICES))
            index.append(len(objects) - 1)
        except OC.UnsupportedShape as ex:
            index.append(-1)
            reasons[i] = f"{entry.part_name}: {ex}"
    return objects, index, reasons


def append_breakable_parts(collision_bytes: bytes, entries, obj_dir: Path, msb, reasons: dict | None = None,
                           leaf_size: int = 4):
    """-> (collision.dsc bytes, collision.bvh bytes with `leaf_size` triangles a leaf, part_index_by_entry).

    part_index_by_entry[i] is the collision part index of entries[i], or -1 when the entry got no part
    (its reason goes into `reasons[i]` if a dict is given). `msb` supplies the part transforms."""
    objects, object_index, why = breakable_objects(entries, msb, obj_dir)
    if reasons is not None:
        reasons.update(why)
    base = len(F.read_collision(collision_bytes).section("CPRT", F.COLL_PART))
    result = append_barriers(collision_bytes, objects, grow=True) if objects else collision_bytes
    bvh, _ = build_bvh(result, leaf_size)
    return result, bvh, [base + k if k >= 0 else -1 for k in object_index]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--parent-map-dir", type=Path, required=True, help="map dir holding collision.dsc")
    parser.add_argument("--out-map-dir", type=Path, required=True)
    parser.add_argument("--map", help="map name, default: the parent directory name")
    args = parser.parse_args()
    from soulstruct.darksouls1r.maps import MSB
    from .gameparam import scan_gameparam
    name = args.map or args.parent_map_dir.name
    map_id = B.map_number(name)
    msb = MSB.from_path(args.game_dir / map_file(name))
    tables, _ = scan_gameparam(args.game_dir)
    entries = B.breakable_table(msb, tables["ObjectParam"].rows, map_id, obj_dir=args.game_dir / "obj")
    parent = (args.parent_map_dir / "collision.dsc").read_bytes()
    reasons: dict = {}
    result, bvh, index = append_breakable_parts(parent, entries, args.game_dir / "obj", msb, reasons)
    args.out_map_dir.mkdir(parents=True, exist_ok=True)
    (args.out_map_dir / "collision.dsc").write_bytes(result)
    (args.out_map_dir / "collision.bvh").write_bytes(bvh)
    report = dict(map=name, entries=len(entries), parts=sum(i >= 0 for i in index),
                  no_camera=sum(not e.flags & B.FLAG_CAM_HIT for e in entries),
                  part_index_by_entry=index, no_part={str(i): r for i, r in reasons.items()},
                  parent_sha256=hashlib.sha256(parent).hexdigest(),
                  collision_sha256=hashlib.sha256(result).hexdigest(), bvh_sha256=hashlib.sha256(bvh).hexdigest())
    (args.out_map_dir / "breakable_collision.json").write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "part_index_by_entry"}, indent=1))


if __name__ == "__main__":
    main()
