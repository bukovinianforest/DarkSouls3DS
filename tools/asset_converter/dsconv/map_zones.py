"""Parts of a map that load by themselves.

The console cannot hold every enemy, object and script of a large map next to its hand-written module. A zone is a set of
the map's floors with everything that belongs to them: the characters and objects standing there, the map pieces and
collision seen from there, and the events that name them. It gets a map name of its own (world_maps.h `LowerBurg`), and
the rest of the converter handles it like any map of the game:

    python -m dsconv.map_zones --game-dir <DSR> --out <folder>

writes a game folder of links to the owner's installation, in which every zone is one more map: its layout file holds the
parts of the zone only, its event script and models are the ones of the whole map. Pass that folder as --game-dir.

`mark` flags the floors of the other side in the converted collision of the whole map and of its zones
(COLL_PART_OTHER_ZONE): they stay solid, but dsconv.map_seams then finds the borders between them like between two maps.
"""
from __future__ import annotations

import argparse
import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import coords, emevd as V, formats as F
from .gamedir import map_file


@dataclass(frozen=True)
class Zone:
    base: str                  # the whole map
    floors: frozenset[str]     # its collision parts that are this zone's floors
    border: frozenset[str]     # the parts of the zone the way out leads over
    beyond: frozenset[str]     # the parts of the rest of the map it leads to
    start: tuple[float, float, float, float]    # where a saved game that was left here goes on: x, y, z and yaw of the MSB
    visit: bool = False        # the whole map at another time of the story, not a part of it: no floors, no borders
    left: frozenset[int] = frozenset()    # the characters of the map that are gone by then
    without: frozenset[int] = frozenset()    # events the runtime has code for


def _hits(*numbers) -> frozenset[str]:
    return frozenset(f"h{n}B1" if isinstance(n, int) else f"h{n}" for n in numbers)


ZONES = {
    # Undead Burg below the stairs of the locked house: the street of the thieves, Capra's yard, the ways to the Depths
    # and to the Firelink aqueduct. The border is the doorway at the top of those stairs (h1104B1 | h1067B1).
    "m10_03_00_00": Zone("m10_01_00_00", _hits(1083, 1084, 1085, 1086, 1087, 1088, 1089, 1090, 1091, 1092, 1093, 1104, 1122,
                                               1124, 1125, 1126, 1127, 1193),
                         _hits(1104), _hits(1067, 1079), (-14.0, -22.96, -94.0, 0.0)),
    # The Undead Asylum when the crow brings the player back (flag 11810000 is on, a condition of event 11810350): the first
    # visit is the hand-written module's. The game has one map; its own number 18_02 is free. The Hollows of the first visit
    # are switched off by that event and the first demon is dead: their models would only take memory. The player comes to
    # the crow's nest (region 1812110).
    "m18_02_00_00": Zone("m18_01_00_00", frozenset(), frozenset(), frozenset(), (3.27, 209.84, -83.48, 180.0), visit=True,
                         left=frozenset({*range(1810101, 1810105), *range(1810106, 1810109), *range(1810110, 1810114), 1810800}),
                         without=frozenset({11810150})),    # the crow's nest (CrowNest)
}
PLAYER_FILTERS = (*range(9), 10, 22)  # hit filters solid for the player (player_collision_layers.h)
ABOVE, BELOW = 1.0, 6.0        # a part belongs to the highest floor in this range of its origin
BESIDE = 3.0                   # or, without one, to the nearest floor this close
VIEW = 60.0                    # scenery kept around the zone: past the runtime's farthest draw distance
WALLS = 3.0                    # collision of the rest of the map kept around the zone's floors
WALKABLE = 0.65


def base_map(map_id: str) -> str:
    """The game's own map of a map name."""
    return ZONES[map_id].base if map_id in ZONES else map_id


class _Floors:
    """The floors of a map by collision part."""

    def __init__(self, collision):
        t = np.asarray(collision.vertices, float)[np.asarray(collision.triangles)]
        n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
        up = np.abs(n[:, 1]) / (np.linalg.norm(n, axis=1) + 1e-12) > WALKABLE
        self.names = [p.name for p in collision.parts]
        self.all, self.all_part = t, np.asarray(collision.tri_part)
        solid = np.array([(p.flags >> F.COLL_PART_FILTER_SHIFT & 255) in PLAYER_FILTERS for p in collision.parts])
        up &= solid[self.all_part]
        self.t, self.part = t[up], self.all_part[up]
        self.lo, self.hi = self.t.min(1), self.t.max(1)

    def at(self, p) -> str | None:
        """The part whose floor is under `p`."""
        near = np.flatnonzero((self.lo[:, 0] <= p[0]) & (self.hi[:, 0] >= p[0]) & (self.lo[:, 2] <= p[2]) & (self.hi[:, 2] >= p[2])
                              & (self.lo[:, 1] <= p[1] + ABOVE) & (self.hi[:, 1] >= p[1] - BELOW))
        best = None
        for k in near:
            a, b, c = self.t[k]
            det = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])
            if abs(det) < 1e-9:
                continue
            u = ((p[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (p[2] - a[2])) / det
            v = ((b[0] - a[0]) * (p[2] - a[2]) - (p[0] - a[0]) * (b[2] - a[2])) / det
            y = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1])
            if u >= 0 and v >= 0 and u + v <= 1 and p[1] - BELOW <= y <= p[1] + ABOVE and (best is None or y > best[0]):
                best = y, self.names[self.part[k]]
        if best:
            return best[1]
        gap = np.linalg.norm(np.maximum(0, np.maximum(self.lo - p, p - self.hi)), axis=1)
        k = int(gap.argmin())
        return self.names[self.part[k]] if gap[k] <= BESIDE else None

    def boxes(self, zone: frozenset[str]) -> tuple[np.ndarray, np.ndarray]:
        """Lowest and highest corners of the zone's floors, one row per part."""
        rows = [np.flatnonzero(self.part == i) for i, n in enumerate(self.names) if n in zone]
        rows = [r for r in rows if len(r)]
        return np.stack([self.lo[r].min(0) for r in rows]), np.stack([self.hi[r].max(0) for r in rows])

    def around(self, zone: frozenset[str]) -> set[str]:
        """Parts with collision within WALLS metres of the zone's floors."""
        cell = 2.0
        own = np.isin(self.part, [i for i, n in enumerate(self.names) if n in zone])
        filled = set()
        for lo, hi in zip(np.floor((self.lo[own] - WALLS) / cell).astype(int), np.floor((self.hi[own] + WALLS) / cell).astype(int)):
            filled.update((x, y, z) for x in range(lo[0], hi[0] + 1) for y in range(lo[1], hi[1] + 1) for z in range(lo[2], hi[2] + 1))
        out = set(zone)
        middle = np.floor(np.concatenate([self.all, self.all.mean(1, keepdims=True)], 1) / cell).astype(int)
        for i, name in enumerate(self.names):
            if name not in out and any(tuple(c) in filled for c in middle[self.all_part == i].reshape(-1, 3)):
                out.add(name)
        return out


def flver_bounds(path: Path) -> tuple:
    """The bounding box in the header of a map piece model."""
    from soulstruct.dcx import decompress
    box = struct.unpack_from("<6f", decompress(path.read_bytes())[0], 0x28)
    return box[:3], box[3:]


def carve(msb, zone: Zone, floors: _Floors, bounds) -> dict:
    """Leaves the zone's parts in `msb` -> what was kept and dropped. `bounds(model)`: the box of a map piece model."""
    present = {c.name for c in msb.collisions}
    if missing := (zone.floors | zone.beyond) - present:
        raise ValueError(f"{zone.base}: no collision part {sorted(missing)}")

    def inside(part) -> bool:
        return floors.at(coords.game_point_to_runtime(part.translate)) in zone.floors
    solid = floors.around(zone.floors)
    own = [c for c in msb.collisions if c.name in zone.floors]
    seen, ways = (set().union(*(getattr(c, groups).enabled_bits for c in own)) for groups in ("display_groups", "navmesh_groups"))
    street = floors.boxes(zone.floors)

    def visible(part, lo=(0, 0, 0), hi=(0, 0, 0)) -> bool:
        if not seen & set(part.draw_groups.enabled_bits):
            return False
        box = coords.to_runtime_points(np.array([[x, y, z] for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])], float),
                                       *coords.msb_matrix(part.translate, part.rotate, part.scale))
        gap = np.maximum(0, np.maximum(street[0] - box.max(0), box.min(0) - street[1]))
        return bool((np.linalg.norm(gap, axis=1) < VIEW).any())
    kept = {id(p) for p in (*(c for c in msb.characters if inside(c)), *(c for c in msb.collisions if c.name in solid),
                            *(p for p in msb.map_pieces if visible(p, *bounds(p.model.name))),
                            *(n for n in msb.navmeshes if ways & set(n.navmesh_groups.enabled_bits)))}
    for start in list(msb.player_starts)[:1]:
        start.translate, start.rotate = type(start.translate)(zone.start[:3]), type(start.rotate)((0, zone.start[3], 0))
        kept.add(id(start))
    owned = {id(o) for o in msb.objects if inside(o)}
    kept |= owned | {id(o) for o in msb.objects if visible(o)}
    for o in msb.objects:
        if id(o) not in owned:
            o.entity_id = -1            # scenery of the rest of the map: no event moves it here
    subtypes = ("map_pieces", "objects", "characters", "player_starts", "collisions", "navmeshes", "dummy_objects",
                "dummy_characters", "connect_collisions")
    report, gone = {}, {id(p) for p in msb.objects} - owned
    for name in subtypes:
        parts = getattr(msb, name)
        before, drop = len(parts), [p for p in parts if id(p) not in kept]
        gone |= {id(p) for p in drop}
        _remove(parts, drop)
        report[name] = [len(parts), before]
    for p in (p for name in (*subtypes, "environments") for p in getattr(msb, name)):
        for field in p.MSB_ENTRY_REFERENCES:  # collisions name the environments, so those all stay
            if id(getattr(p, field)) in gone and id(getattr(p, field)) not in kept:
                setattr(p, field, None)
    for name in ("lights", "sounds", "vfx", "wind", "treasures", "spawners", "messages", "obj_acts", "spawn_points",
                 "map_offsets", "navigation", "npc_invasions"):
        entries = getattr(msb, name, None)
        if not entries:
            continue
        before = len(entries)
        _remove(entries, [e for e in entries if any(id(v) in gone for v in _references(e))])
        report[name] = [len(entries), before]
    return report


def _remove(entries, drop: list) -> None:
    for index in sorted((i for i, e in enumerate(entries) if any(e is d for d in drop)), reverse=True):
        entries.pop(index)


def _references(entry) -> list:
    out = []
    for field in entry.MSB_ENTRY_REFERENCES:
        value = getattr(entry, field)
        out += value if isinstance(value, (list, tuple)) else [value]
    return [v for v in out if v is not None]


def layout(game: Path, map_id: str):
    """(layout of a zone, what `carve` kept) from the game's own files."""
    from soulstruct.darksouls1r.maps import MSB
    from .collision import load_collision
    zone = ZONES[map_id]
    folder = Path(game) / "map" / zone.base
    msb = MSB.from_path(Path(game) / map_file(zone.base))
    if zone.visit:
        for start in list(msb.player_starts)[:1]:
            start.translate, start.rotate = type(start.translate)(zone.start[:3]), type(start.rotate)((0, zone.start[3], 0))
        before = len(msb.characters)
        _remove(msb.characters, [c for c in msb.characters if int(c.entity_id) in zone.left])
        return msb, dict(characters=[len(msb.characters), before])
    return msb, carve(msb, zone, _Floors(load_collision(msb, folder / f"h{zone.base[1:]}.hkxbhd")),
                      lambda model: flver_bounds(folder / f"{model}A{zone.base[1:3]}.flver.dcx"))


def own_events(game: Path, map_id: str, events: dict, instances: list) -> list:
    """The event starts of a zone: all but those that name parts of the map and none of the zone's."""
    if map_id not in ZONES or ZONES[map_id].visit:
        return instances
    from soulstruct.darksouls1r.maps import MSB
    whole = entities(MSB.from_path(Path(game) / map_file(base_map(map_id))))
    own = entities(layout(game, map_id)[0])
    out = []
    for inst in instances:
        named = {i.int(at) for i in events[inst.event].resolved(inst.args) for at, _ in V.ENTITIES.get(i.kind, ())} & whole
        if not named or named & own:
            out.append(inst)
    return out


def entities(msb) -> set[int]:
    return {int(p.entity_id) for name in ("objects", "characters", "collisions", "map_pieces") for p in getattr(msb, name)
            if int(getattr(p, "entity_id", -1)) > 0}


def _link(source: Path, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    target.unlink(missing_ok=True)
    target.symlink_to(source.resolve())


def overlay(game: Path, out: Path, zones=None) -> dict:
    """The game folder in which the zones are maps."""
    game, out, report = Path(game).resolve(), Path(out), {}
    for path in game.iterdir():
        if path.name not in ("map", "event", "script"):
            _link(path, out / path.name)
    expanded = ("event", "map", "map/MapStudio", "script", "script/talk")
    for folder in expanded:
        if (out / folder).is_symlink():
            (out / folder).unlink()
        for path in (game / folder).iterdir():
            if path.relative_to(game).as_posix() not in expanded:
                _link(path, out / folder / path.name)
    for map_id, zone in ZONES.items():
        if zones and map_id not in zones:
            continue
        base = zone.base
        for path in (game / "map" / base).iterdir():
            _link(path, out / "map" / map_id / path.name.replace(base[1:], map_id[1:]))
        for folder in ("event", "script", "script/talk"):
            for path in (game / folder).glob(f"{base}.*"):
                _link(path, out / folder / path.name.replace(base, map_id))
        msb, report[map_id] = layout(game, map_id)
        target = out / map_file(map_id)
        target.unlink(missing_ok=True)
        msb.write(target)
    return report


def mark(data: bytes, name: str) -> bytes:
    """collision.dsc of the whole map or of a zone, with COLL_PART_OTHER_ZONE on the map parts of the other side and
    only there. Objects and borrowed parts (map_seams) are never marked."""
    if name in ZONES and not ZONES[name].visit:
        def other(part): return part not in ZONES[name].floors
    else:
        zones = frozenset().union(*(z.floors for z in ZONES.values() if z.base == name))
        def other(part): return part in zones
    header = list(F.FILE_HEADER.unpack_from(data))
    offset, _, count = F.read_collision(data).sections["CPRT"]
    out = bytearray(data)
    for i in range(count):
        row = list(F.COLL_PART.unpack_from(out, offset + i * F.COLL_PART.size))
        row[-1] &= ~F.COLL_PART_OTHER_ZONE
        if not row[-1] & (F.COLL_PART_OBJECT | F.COLL_PART_NEIGHBOUR) and other(row[0].rstrip(b"\0").decode()):
            row[-1] |= F.COLL_PART_OTHER_ZONE
        F.COLL_PART.pack_into(out, offset + i * F.COLL_PART.size, *row)
    header[7] = zlib.crc32(out[F.FILE_HEADER.size:header[6]])
    F.FILE_HEADER.pack_into(out, 0, *header)
    return bytes(out)


def main(argv=None) -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args(argv)
    for name, rows in overlay(args.game_dir, args.out).items():
        print(name, *(f"{k} {a}/{b}" for k, (a, b) in rows.items()))


if __name__ == "__main__":
    main()
