"""The places where the floors of two neighbouring maps meet: maps/<map>/seams.dsw and the borrowed collision.

All maps of the game share one coordinate system, and an MSB ConnectCollision names the neighbour a map loads beside
itself. Their floors meet edge to edge, so a player who leaves the last floor of one map stands on the first floor of
the other. For each map this step finds those places in the converted collision and keeps the neighbour's floor
triangles around them; the runtime (runtime/map_seams.h) changes the map when only such a triangle is under the feet.

The original loads both maps there, and a corridor often has one wall in each. So the neighbour's solid collision within
BORROW metres of a border is also copied into the map's collision.dsc (parts "~<name>", COLL_PART_NEIGHBOUR), and
collision.bvh and the checksum in breakables.dbk follow. Copies of an earlier run are replaced, so the step repeats.
Objects the neighbour's own events take away stay behind (`removed`): this map would never hear of it, and the fog of
online play, which event 0 of a map removes in single player, stood in the doorways of its neighbours as a solid wall.

    python -m dsconv.map_seams --game-dir <DSR> --maps-dir <data>/maps [--map m10_00_00_00 ...] [--report seams.json]

A lift that joins two maps (LIFTS) counts as the floor it is where it meets the other map, and that map borrows its
platform as the moving part it is. Any other connection without meeting floors (a fall, a cutscene) gives no seam. Firelink <-> Undead Burg is left out:
its seams are hand-written (runtime/burg_transition.h). A zone (dsconv.map_zones) has the connections of its map and the
border it is cut along; the floors of the other side are flagged first, so a border never leads to the wrong one.
"""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
import os
import struct
from pathlib import Path

import numpy as np

from . import formats as F
from .gamedir import map_file, playable_maps
from .map_zones import PLAYER_FILTERS, ZONES, mark

HAND_WRITTEN = {("m10_01_00_00", "m10_02_00_00"), ("m10_02_00_00", "m10_01_00_00"), ("m10_02_00_00", "m10_03_00_00")}
# (its map, the map it reaches) -> the platform's collision part and how far above its bind pose it stands there (clip 20
# of o6200). Both maps have the event that runs it (people.Residents.next_door).
LIFTS = {("m16_00_00_00", "m10_02_00_00"): ("o6200_0000_L0", 62.5)}
# (its map, the map it is lent to) -> (events, objects): the walls such an event takes away that must stand on both sides
# until then. The other map runs the event too (gameplay.map_events). 1701710 is the golden fog before the Archives.
GATES = {("m17_00_00_00", "m15_01_00_00"): (frozenset({11700085}), frozenset({1701710}))}
STEP = 0.1            # floor raster, metres
COARSE = 4            # coarse cells of STEP * COARSE choose where the fine raster is needed
REACH = 0.6           # a floor cell belongs to a seam when the other floor is this close beside it
HEIGHT = 0.5          # and within this height
SAME_FLOOR = 0.35     # both maps have the floor here
MIN_CELLS = 5         # smaller contacts are wall tops and cracks
MARGIN = 3.0          # neighbour floor kept beyond the contact: what one roll can cross before the change
WALKABLE = 0.65       # floor normal the runtime accepts
BORROW = 6.0          # neighbour collision kept around the contact: a roll or a jump past the border, and the walls beside it


def map_id(name: str) -> int:
    return int(name[1:3]) * 100 + int(name[4:6])


def connections(game: Path) -> dict[tuple[str, str], set[str]]:
    """(map, neighbour) -> the map's collision parts and models a ConnectCollision ties to the neighbour."""
    from soulstruct.darksouls1r.maps import MSB
    out = defaultdict(set)
    for name in playable_maps(game):
        for part in MSB.from_path(Path(game) / map_file(name)).connect_collisions:
            area, block, *_ = part.connected_map_id
            if area >= 0 and block >= 0 and part.collision:
                out[name, f"m{area:02}_{block:02}_00_00"] |= {part.collision.name, part.collision.model.name}
    for name, zone in ZONES.items():
        if zone.visit:
            continue                                     # the same map at another time: one comes there by the story
        for (own, other), parts in list(out.items()):
            if own == zone.base:
                out[name, other] |= parts
            elif other == zone.base:
                out[own, name] |= parts
        out[name, zone.base], out[zone.base, name] = set(zone.border), set(zone.beyond)
    return dict(out)


def removed(game: Path, name: str) -> dict[str, int]:
    """The objects of a map that its events take away, at once or in time: part name -> entity id."""
    from soulstruct.darksouls1r.maps import MSB
    from . import emevd as V
    events, taken = V.load(V.script_path(game, name)), set()
    for start in V.instances(events):
        for i in events[start.event].resolved(start.args):
            if i.kind == (2005, 1) or i.kind == (2005, 3) and not i.args[4]:     # destroyed, switched off
                taken.add(i.int(0))
            elif i.kind == (5, 0):                                               # waits for its end by a blow
                taken.add(i.int(4))
    return {o.name: int(o.entity_id) for o in MSB.from_path(Path(game) / map_file(name)).objects
            if int(o.entity_id) > 0 and int(o.entity_id) in taken}


def floors(data: bytes) -> dict:
    c = F.read_collision(data)
    raw, _ = c.section("CVTX")
    vertices = np.frombuffer(raw, "<f4").reshape(-1, 3).astype(float)
    rows = c.section("CTRI", F.COLL_TRIANGLE)
    parts = c.section("CPRT", F.COLL_PART)
    part = np.array([t[3] for t in rows])
    triangles = vertices[np.array([t[:3] for t in rows])]
    normal = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
    up = np.abs(normal[:, 1]) / (np.linalg.norm(normal, axis=1) + 1e-12)
    flags = np.array([p[-1] for p in parts])
    filters = np.where(flags & 4, flags >> 8 & 255, 0)
    solid = np.isin(filters, PLAYER_FILTERS) & (flags & (F.COLL_PART_DOOR | F.COLL_PART_BREAKABLE | F.COLL_PART_ZONE_ONLY
                                                         | F.COLL_PART_NEIGHBOUR) == 0)
    own = solid & (flags & F.COLL_PART_OTHER_ZONE == 0)
    return dict(triangles=triangles, part=part, names=[p[0].rstrip(b"\0").decode() for p in parts],
                solid=solid[part], floor=own[part] & (up > WALKABLE))


def raster(triangles, step: float, lo, hi, mask=None) -> dict[tuple[int, int], list[float]]:
    """Floor heights at the grid points inside each triangle."""
    out = defaultdict(list)
    for a, b, c in triangles:
        x0, x1 = max(min(a[0], b[0], c[0]), lo[0]), min(max(a[0], b[0], c[0]), hi[0])
        z0, z1 = max(min(a[2], b[2], c[2]), lo[2]), min(max(a[2], b[2], c[2]), hi[2])
        det = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])
        if x0 > x1 or z0 > z1 or abs(det) < 1e-9:
            continue
        ix, iz = np.meshgrid(np.arange(np.ceil(x0 / step), np.floor(x1 / step) + 1),
                             np.arange(np.ceil(z0 / step), np.floor(z1 / step) + 1), indexing="ij")
        px, pz = ix * step - a[0], iz * step - a[2]
        u = (px * (c[2] - a[2]) - (c[0] - a[0]) * pz) / det
        v = ((b[0] - a[0]) * pz - px * (b[2] - a[2])) / det
        inside = (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
        y = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1])
        for i, k, h in zip(ix[inside].astype(int), iz[inside].astype(int), y[inside]):
            if lo[1] <= h <= hi[1] and (mask is None or (i // COARSE, k // COARSE) in mask):
                out[i, k].append(float(h))
    return out


def beside(own: dict, other: dict) -> list[tuple[float, float, float]]:
    """Cells of `other`'s floor that `own` has not, next to a floor of `own`."""
    n = round(REACH / STEP)
    around = sorted((i, k) for i in range(-n, n + 1) for k in range(-n, n + 1) if (i * i + k * k) * STEP * STEP <= REACH * REACH + 1e-9)
    out = []
    for (i, k), heights in other.items():
        for y in heights:
            if any(abs(h - y) < SAME_FLOOR for h in own.get((i, k), ())):
                continue
            if any(abs(h - y) < HEIGHT for di, dk in around for h in own.get((i + di, k + dk), ())):
                out.append((i * STEP, y, k * STEP))
    return out


def clusters(points) -> list[tuple[np.ndarray, np.ndarray, int]]:
    out: list = []
    for p in points:
        lo, hi, n = np.array(p), np.array(p), 1
        rest = []
        for c in out:
            if (c[0] - 1.5 < p).all() and (p < c[1] + 1.5).all():
                lo, hi, n = np.minimum(lo, c[0]), np.maximum(hi, c[1]), n + c[2]
            else:
                rest.append(c)
        out = rest + [(lo, hi, n)]
    return [c for c in out if c[2] >= MIN_CELLS]


def meet(own: dict, other: dict, own_names: set[str], other_names: set[str]) -> list[dict]:
    """Seams from `own` to `other`: the box of the contact and the other map's floor triangles in it."""
    points = [m["triangles"][np.isin(m["part"], [i for i, n in enumerate(m["names"]) if n in names])].reshape(-1, 3)
              for m, names in ((own, own_names), (other, other_names))]
    points = np.concatenate(points)
    if not len(points):
        return []
    lo, hi = points.min(0) - MARGIN, points.max(0) + MARGIN

    def near(m):
        t = m["triangles"]
        return t[m["floor"] & (t.max(1) >= lo).all(1) & (t.min(1) <= hi).all(1)]
    a, b = near(own), near(other)
    coarse_a, coarse_b = raster(a, STEP * COARSE, lo, hi), raster(b, STEP * COARSE, lo, hi)
    mask = {(i + p, k + q) for (i, k), ys in coarse_a.items()
            if any(abs(y - h) < 1 for di in range(-3, 4) for dk in range(-3, 4)
                   for h in coarse_b.get((i + di, k + dk), ()) for y in ys)
            for p in range(-2, 3) for q in range(-2, 3)}
    out = []
    for c_lo, c_hi, cells in clusters(beside(raster(a, STEP, lo, hi, mask), raster(b, STEP, lo, hi, mask))):
        box_lo, box_hi = c_lo - MARGIN, c_hi + MARGIN
        patch = b[(b.max(1) >= box_lo).all(1) & (b.min(1) <= box_hi).all(1)]
        out.append(dict(lo=box_lo, hi=box_hi, contact=(c_lo, c_hi), cells=cells, triangles=patch))
    return sorted(out, key=lambda s: tuple(s["lo"]))


def pack(seams: list[dict]) -> bytes:
    rows, triangles = [], []
    for s in seams:
        rows.append(F.MAP_SEAM.pack(s["map"], *s["lo"], *s["hi"], len(triangles), len(s["triangles"])))
        triangles += [F.SEAM_TRIANGLE.pack(*t.reshape(-1)) for t in s["triangles"]]
    w = F.ContainerWriter(F.SEAM_MAGIC, F.SEAM_VERSION)
    w.add_section("SEAM", b"".join(rows), len(rows))
    w.add_section("TRIS", b"".join(triangles), len(triangles))
    return w.build()


def meeting(blob: bytes, name: str, other: str) -> bytes:
    """The collision of map `name` as it meets map `other`: a lift between them stands there and is a floor."""
    if (name, other) not in LIFTS:
        return blob
    from .gameplay import burg_taurus_route, firelink_lift
    part, height = LIFTS[name, other]
    data, env, container = burg_taurus_route._read(blob)
    index = next((i for i, p in enumerate(data.parts) if p.name == part), None)
    if index is None:
        return blob
    moved = np.unique(data.triangles[data.tri_part == index])
    data.vertices = data.vertices.copy()
    data.vertices[moved] += np.array([0, height, 0], np.float32)
    data.parts[index].flags &= ~F.COLL_PART_DOOR
    return firelink_lift._collision_bytes(data, env, container, "map", "a lift where it meets the next map")


def build(game: Path, maps_dir: Path, only=None) -> dict[str, list[dict]]:
    links = connections(game)
    present = {p.name for p in maps_dir.iterdir() if (p / "collision.dsc").is_file()}
    cache: dict[tuple, dict] = {}

    def load(name, other):
        key = name, other if (name, other) in LIFTS else None
        if key not in cache:
            cache[key] = floors(meeting(mark((maps_dir / name / "collision.dsc").read_bytes(), name), name, other))
        return cache[key]
    out: dict[str, list[dict]] = {m: [] for m in sorted(present) if not only or m in only}
    for own in out:
        for other in sorted({b for a, b in links if a == own} | {a for a, b in links if b == own}):
            if other not in present or (own, other) in HAND_WRITTEN:
                continue
            for s in meet(load(own, other), load(other, own), links.get((own, other), set()), links.get((other, own), set())):
                out[own].append(dict(s, map=map_id(other), name=other))
    return out


def _without(own: bytes, added: int):
    """A collision.dsc without the parts with a flag of `added` -> (data, env, container, kept triangles). Parts another
    step wrote behind them (the doors of Firelink, the walls of light of the Burg) move up."""
    from .gameplay import burg_taurus_route
    data, env, container = burg_taurus_route._read(own)
    stays = np.array([not p.flags & added for p in data.parts])
    keep = stays[data.tri_part]
    held = np.ones(len(data.vertices), bool)
    held[data.triangles[~keep]] = False
    held[data.triangles[keep]] = True
    data.vertices = data.vertices[held]
    data.triangles = (np.cumsum(held) - 1)[data.triangles].astype(np.uint32)
    data.tri_part = (np.cumsum(stays) - 1)[data.tri_part].astype(np.uint16)
    data.triangles, data.tri_part = data.triangles[keep], data.tri_part[keep]
    data.tri_material, data.tri_flags = data.tri_material[keep], data.tri_flags[keep]
    data.parts = [p for p, stay in zip(data.parts, stays) if stay]
    return data, env, container, keep


def plain(own: bytes) -> bytes:
    """A collision.dsc without breakable props and borrowed borders: what those two steps start from."""
    from .gameplay import firelink_lift
    data, env, container, keep = _without(own, F.COLL_PART_BREAKABLE | F.COLL_PART_NEIGHBOUR)
    return own if keep.all() else firelink_lift._collision_bytes(data, env, container, "map", "borrowed border collision")


def borrow(own: bytes, neighbours: list[tuple], leaf: int, moving) -> tuple[bytes, bytes, int]:
    """`own` collision.dsc with every neighbour's solid triangles around its seams -> (collision, bvh, triangles).
    A neighbour is its collision as it meets this map, the seams and, where it lends its lift, the row of LIFTS: the whole
    platform comes back in its bind pose, for this map's own copy of the lift to carry. Last, the parts it keeps to itself.
    `moving(collision, bvh)` applies the travel sweep of the map's moving parts (breakable_pack.sweep_moving_parts)."""
    from .bvh import build_bvh
    from .collision import CollisionPart
    from .gameplay import burg_taurus_route, firelink_lift
    data, env, container, keep = _without(own, F.COLL_PART_NEIGHBOUR)

    def key(t):  # the same triangle in both maps, to a centimetre, whatever its winding
        return tuple(sorted(tuple(p) for p in np.round(t * 100).astype(int).tolist()))
    known = {key(t) for t in data.vertices[data.triangles[floors(own)["solid"][keep]]]}
    added = 0
    for blob, seams, *more in neighbours:
        other, _, _ = burg_taurus_route._read(blob)
        platform, height = more[0] if more and more[0] else (None, 0)
        kept = more[1] if len(more) > 1 else ()
        t = other.vertices[other.triangles].astype(float)
        near = np.zeros(len(t), bool)
        for s in seams:
            lo, hi = s["contact"][0] - BORROW, s["contact"][1] + BORROW
            near |= (t.max(1) >= lo).all(1) & (t.min(1) <= hi).all(1)
        near &= floors(blob)["solid"] & np.array([p.name not in kept for p in other.parts])[other.tri_part]
        near[near] = [key(x) not in known for x in t[near]]
        for index in np.unique(other.tri_part[near]):
            lent = other.parts[index].name == platform
            sel = np.flatnonzero((near | lent) & (other.tri_part == index))
            used, faces = np.unique(other.triangles[sel], return_inverse=True)
            vertices, part = other.vertices[used].astype(np.float32), other.parts[index]
            vertices[:, 1] -= height * lent
            data.triangles = np.concatenate([data.triangles, faces.reshape(-1, 3) + len(data.vertices)]).astype(np.uint32)
            data.vertices = np.concatenate([data.vertices, vertices])
            data.tri_part = np.concatenate([data.tri_part, np.full(len(sel), len(data.parts), np.uint16)])
            data.tri_material = np.concatenate([data.tri_material, other.tri_material[sel]]).astype(np.uint8)
            data.tri_flags = np.concatenate([data.tri_flags, other.tri_flags[sel]]).astype(np.uint8)
            # "The other zone" is said from the neighbour's side: seen from here the same floor may be the map's own.
            flags = part.flags & ~F.COLL_PART_OTHER_ZONE | F.COLL_PART_NEIGHBOUR
            if lent:
                flags |= F.COLL_PART_DOOR
            data.parts.append(CollisionPart("~" + part.name[:14], [0] * 4, [0] * 4, None, vertices.min(0),
                                            vertices.max(0), flags))
            added += len(sel)
    out = firelink_lift._collision_bytes(data, env, container, "map", "borrowed border collision")
    return out, moving(out, build_bvh(out, leaf)[0]), added


def store(path: Path, data: bytes) -> None:  # a new file, never written through a hard link of another bundle
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(data)
    os.replace(temporary, path)


def lend(maps_dir: Path, seams: dict[str, list[dict]], gone: dict[str, dict[str, int]]) -> dict[str, int]:
    """Rewrites collision.dsc, collision.bvh and the collision checksum of breakables.dbk of every map in `seams`.
    `gone`: `removed` of every map."""
    from . import breakable_pack, validate
    from .bvh import build_bvh
    source = {n: (maps_dir / n / "collision.dsc").read_bytes()
              for n in {*seams, *(s["name"] for rows in seams.values() for s in rows)}}
    marked = {n: mark(data, n) for n, data in source.items()}
    out = {}
    for name, rows in seams.items():
        folder, leaf = maps_dir / name, breakable_pack.BVH_LEAF_SIZE.get(name, 4)

        def moving(collision, bvh):
            return breakable_pack.sweep_moving_parts(collision, bvh, folder)[0]
        old_bvh = (folder / "collision.bvh").read_bytes()
        if moving(source[name], build_bvh(source[name], leaf)[0]) != old_bvh:
            raise ValueError(f"{name}: collision.bvh is not the one this step can rebuild")
        others = sorted({s["name"] for s in rows})
        new, bvh, out[name] = borrow(marked[name], [(meeting(marked[o], o, name), [s for s in rows if s["name"] == o],
                                                     LIFTS.get((o, name)),
                                                     {part for part, entity in gone[o].items()
                                                      if entity not in GATES.get((o, name), ((), ()))[1]})
                                                    for o in others], leaf, moving)
        if new == source[name]:
            continue
        files = [("collision.dsc", new), ("collision.bvh", bvh)]
        dbk = folder / "breakables.dbk"
        if dbk.is_file():
            crc = [struct.pack("<I", F.FILE_HEADER.unpack_from(b, 0)[7]) for b in (source[name], new)]
            pack_bytes = dbk.read_bytes()
            if pack_bytes.count(crc[0]) != 1:
                raise ValueError(f"{name}: breakables.dbk does not belong to this collision")
            pack_bytes = pack_bytes.replace(*crc)
            errors = validate.validate_breakables_bytes(pack_bytes, (folder / "scene.dsm").read_bytes(), new)["errors"]
            if errors:
                raise ValueError(f"{name}: {errors}")
            files.append(("breakables.dbk", pack_bytes))
        for file, data in files:
            store(folder / file, data)
    return out


def main(argv=None) -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", required=True, type=Path)
    ap.add_argument("--maps-dir", required=True, type=Path)
    ap.add_argument("--map", nargs="*")
    ap.add_argument("--report", type=Path)
    args = ap.parse_args(argv)
    result = build(args.game_dir, args.maps_dir, args.map)
    for name in result:
        if (args.maps_dir / name).is_symlink():  # a test bundle that borrows this map from another one
            raise SystemExit(f"{args.maps_dir / name} is a link into another bundle; copy the map first")
    neighbours = {s["name"] for rows in result.values() for s in rows}
    borrowed = lend(args.maps_dir, result, {n: removed(args.game_dir, n) for n in sorted(neighbours)})
    report = {}
    for name, seams in result.items():
        target = args.maps_dir / name / "seams.dsw"
        if seams:
            store(target, pack(seams))
        else:
            target.unlink(missing_ok=True)
        report[name] = [dict(to=s["name"], cells=s["cells"], triangles=len(s["triangles"]),
                             contact=[[round(float(v), 2) for v in p] for p in s["contact"]]) for s in seams]
        print(name, *(f"{r['to'][:6]}:{r['triangles']}" for r in report[name]), "borrowed", borrowed[name])
    if args.report:
        args.report.write_text(json.dumps(report, indent=1) + "\n")


if __name__ == "__main__":
    main()
