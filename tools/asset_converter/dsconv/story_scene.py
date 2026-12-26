"""The game's own scenes (remo) played by the runtime's one scene player: whatever a map's script shows with
PlayCutscene and SCENES names, from data alone.

    python -m dsconv.story_scene --game-dir <DSR> --map m18_00_00_00 --map-dir <converted map> --player <chars/c0000>

Writes per scene `cutscene_<id>.dcc` (camera), `.dcs` (sounds) and `.dst` (version 2): the cuts with the map parts they
show (and whether their scenery is another map's), the people as local transforms of their converted skeletons (rotations
of 16 bits, resampled), the props (moving map objects and pieces: root rows and, where bones move against the root, the
bones), the marks the effects stand on, fades and spoken lines.
`map_sounds` and `map_effects` ask here for the sounds and effects of a map's scenes, so this module runs before them.
"""
from __future__ import annotations

import argparse
import json
import math
import re
import struct
import zlib
from pathlib import Path

import numpy as np

from . import formats as F
from .character import mirror_q, mirror_t
from .cutscene_actor import TICK_RATE
from .cutscene_audio import export_cues, read_remo_cues
from .cutscene_camera import export_camera_binder

# Map -> the scenes SHOWN in it (decided by the area/block of the scene's own part names, which for every scene here equals the
# scene id AABBxx; the map that CALLS a scene is not the map it is shown in: the second halves 130120, 180040, 100250, 130021,
# 180041, 160050 and the first halves that end in another map are listed where their parts live). 120130 (random warp) has no
# cuts to play and 150010 has no .tae: neither is here.
SCENES = {
    "m10_00_00_00": (100000,),
    "m10_01_00_00": (100105, 100110),
    "m10_02_00_00": (100240, 100250),
    "m11_00_00_00": (110000, 110035),
    "m12_00_00_00": (120000, 120002, 120003),
    "m12_01_00_00": (120100, 120110, 120140),
    "m13_00_00_00": (130000, 130010, 130020, 130021),
    "m13_01_00_00": (130100, 130110, 130111, 130120, 130121),
    "m14_00_00_00": (140000, 140010, 140015),
    "m14_01_00_00": (140100, 140115, 140116, 140117, 140118, 140120),
    "m15_00_00_00": (150000, 150002),
    "m15_01_00_00": (150100, 150110, 150111, 150120, 150121, 150130, 150132, 150135, 150140, 150152, 150155, 150157, 150160, 150161),
    "m16_00_00_00": (160000, 160010, 160040, 160050),
    "m17_00_00_00": (170000, 170010),
    "m18_00_00_00": (180000, 180001, 180010, 180015, 180040, 180041, 180050, 180051, 180060),
}
# A scene that carries the player from one map to another: the cuts of the second, which that map plays after the journey (its
# own .dst; each file marks the other map's cuts as elsewhere). The cuts name the first map's collision alone, so the floor of
# the second is given here: the one the scenes back start from (150130 stands on h1000B1, 150000 on h2100B0).
LANDS = {150000: ("m15_01_00_00", (60, 80, 100), "h1000B1_0000"), 150002: ("m15_01_00_00", (100,), "h1000B1_0000"),
         150130: ("m15_00_00_00", (200, 201, 202), "h2100B0_0000"), 150132: ("m15_00_00_00", (200,), "h2100B0_0000")}
PLAYER = "c0000_0000"
STEP = {PLAYER: 2}                      # source frames (30 a second) between two rows; everybody else: 3
OTHERS = 3
# Limits of gameplay/cutscene/story_scene.h (the runtime refuses what exceeds them); REAL_MAXIMA in NOTE.md.
MAX_CUTS, MAX_ACTORS, MAX_MARKS, MAX_PROPS, MAX_MODELS, MAX_BONES = 16, 12, 16, 40, 8, 768
MAX_BYTES = 6 * 1024 * 1024
FADE_IN, FADE_OUT, EFFECT, TEXT = 0, 1, 2, 3
EVENT = {0: FADE_IN, 1: FADE_OUT, 96: EFFECT, 21: TEXT}
FINAL_CUT = 99999                       # the animation that puts everything back
# The mark an effect's third number names. HYPOTHESIS (KB): the numbers follow the marks' order of appearance; 20 has none.
MARKS = {1: "d0000_0000", 2: "d0000_2000", **{3 + n: f"d0000_{5000 + n}" for n in range(9)}}


def scenes_of(map_id: str) -> tuple[int, ...]:
    """The scenes a map plays: those of its script and those that end in it."""
    return (*SCENES.get(map_id, ()), *(s for s, (lands, _, _) in LANDS.items() if lands == map_id))


def scene_file(game: Path, scene: int) -> Path:
    return game / "remo" / f"scn{scene}.remobnd.dcx"


def _timeline(game: Path, scene: int):
    from soulstruct.containers import Binder
    from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoTAE
    binder = Binder.from_path(scene_file(game, scene))
    return binder, RemoTAE.from_bytes(next(e.data for e in binder.entries if e.name.lower().endswith(".tae")))


def scene_sounds(game: Path, map_id: str) -> set[tuple[int, int]]:
    """(type, id) of what the map's scenes play."""
    return {(c.sound_type, c.sound_id) for s in scenes_of(map_id) for c in read_remo_cues(scene_file(game, s))}


def sound_projects(game: Path, map_id: str) -> list[str]:
    """The sound projects of the map's scenes: `frpg_p<scene>`, those of the addition `fdlc_p<scene>`."""
    names = [f"{kind}_p{s}" for s in scenes_of(map_id) for kind in ("frpg", "fdlc")]
    return [n for n in names if any((game / "sound").glob(f"{n}.fev*"))]


def effect_key(scene: int, effect: int, mark: int) -> int:
    """`entity` of a placed effect that belongs to a scene: the player of scenes moves it, the script never names it."""
    return 0x80000000 | (scene % 1000) << 16 | (effect % 1000) << 6 | mark


def scene_effects(game: Path, map_id: str) -> list[tuple[int, int]]:
    """(effect, its key) of every effect the map's scenes light on a mark that is known."""
    out = set()
    for scene in scenes_of(map_id):
        _, tae = _timeline(game, scene)
        for animation in tae.animations:
            for e in animation.events if animation.animation_id != FINAL_CUT else ():
                if e.event_type == 96:
                    effect, _, mark = struct.unpack_from("<3i", e.data)
                    if effect > 0 and mark in MARKS:
                        out.add((effect, effect_key(scene, effect, mark)))
    return sorted(out)


def _parts_full(hkx, area_block):
    """Name -> (kind, frames, name in the MSB, (area, block) of the MSB). A stray root bone (`Dummy`) is no part."""
    from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoAnimationHKX, RemoCut
    known, own = re.compile(r"^(A\d\dB\d\d_)?[mchod]\d{4}"), RemoAnimationHKX.get_root_bones_by_name
    RemoAnimationHKX.get_root_bones_by_name = lambda self, *a, **k: {n: b for n, b in own(self, *a, **k).items() if known.match(n)}
    try:
        cut = RemoCut("cut", hkx, None)
        cut.load_remo_parts(area_block, {})
    finally:
        RemoAnimationHKX.get_root_bones_by_name = own
    return {p.name: (str(kind), p.cut_arma_frames["cut"], p.map_part_name, tuple(p.map_area_block))
            for kind, parts in cut.remo_parts.items() for p in parts}


def _parts(hkx, area_block):
    """Name -> (kind, frames)."""
    return {n: (k, f) for n, (k, f, _, _) in _parts_full(hkx, area_block).items()}


def _matrix(t, q) -> np.ndarray:
    x, y, z, w = np.asarray(q, float) / np.linalg.norm(q)
    m = np.eye(4)
    m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                 [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                 [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    m[:3, 3] = t
    return m


def _quaternion(m: np.ndarray) -> np.ndarray:
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[0, 1] + m[1, 0], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
                  [m[0, 2] + m[2, 0], m[1, 2] + m[2, 1], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]]) / 3
    return np.linalg.eigh(k)[1][:, 3]


def _pose(transform) -> tuple[np.ndarray, np.ndarray]:
    r = transform.rotation
    return np.array(mirror_t(tuple(transform.translation)), float), np.array(mirror_q([r.x, r.y, r.z, r.w]), float)


def turned(degrees: float, t, q=(0.0, 0.0, 0.0, 1.0)) -> tuple[np.ndarray, np.ndarray]:
    """A pose (runtime space) after a turn of the game's space about y: its z is the port's turned over, so is the turn."""
    m = _matrix(t, q)
    a = -math.radians(degrees)
    about = _matrix((0.0, 0.0, 0.0), (0.0, math.sin(a / 2), 0.0, math.cos(a / 2)))
    m = about @ m
    return m[:3, 3], _quaternion(m)


def _halfway(q: np.ndarray, previous) -> np.ndarray:
    q = q / np.linalg.norm(q)
    return -q if previous is not None and float(q @ previous) < 0 else q


def skeleton(path: Path):
    """The bones of a converted character and the check that ties a scene to them."""
    bones = F.read_character(path.read_bytes()).section("BONE", F.CHAR_BONE)
    check = zlib.crc32(b"".join(b[-1] + struct.pack("<h", b[0]) for b in bones)) & 0xFFFFFFFF
    return [(b[-1].rstrip(b"\0").decode(), b[0], np.array(b[14:17]), np.array(b[17:21])) for b in bones], check


def _shorts(q) -> tuple[int, ...]:
    return tuple(int(v) for v in np.clip(np.rint(np.asarray(q) * 32767), -32767, 32767))


def actor(name: str, model: str, frames, step: int, bones=(), check: int = 0, origin=(0.0, 0.0, 0.0),
          turn: float = 0.0) -> tuple[tuple, bytes, dict]:
    """One part of one cut: its row and its data (constant locals, root rows, animated rows). `origin`: where the scene's
    coordinates start in the map's (runtime space), added to every root; `turn`: how they are turned (`turned`)."""
    picked = [frames[min(i * step, len(frames) - 1)] for i in range(math.ceil((len(frames) - 1) / step) + 1)]
    roots, previous = bytearray(), None
    for frame in picked:
        t, q = _pose(frame.root_motion)
        t, q = turned(turn, t, q) if turn else (t, q)
        t = t + np.asarray(origin, float)
        previous = _halfway(q, previous)
        roots += struct.pack("<3f4h", *t, *_shorts(previous))
    prefix, absent = f"{name}_", set()
    local = np.zeros((len(picked), len(bones), 10))   # place, turn, scale across the bone: it moves the skin alone
    for f, frame in enumerate(picked):
        world = []
        for b, (bone, parent, t, q) in enumerate(bones):
            source = frame.bone_transforms.get(bone) or frame.bone_transforms.get(prefix + bone)
            above = world[parent] if parent >= 0 else np.eye(4)
            if source is None:
                absent.add(bone)
                m = above @ _matrix(t, q)
            else:
                m = _matrix(*_pose(source))
            world.append(m)
            own = np.linalg.inv(above) @ m
            local[f, b, :3] = own[:3, 3]
            local[f, b, 3:7] = _halfway(_quaternion(own), local[f - 1, b, 3:7] if f else None)
            local[f, b, 7:10] = 1 if source is None else [float(v) for v in tuple(source.scale)[:3]]
    if bones and len(absent) == len(bones):
        raise ValueError(f"{name}: no bone of the converted model is in the scene")
    moves = [bool(np.ptp(local[:, b, :3], axis=0).max() > 5e-4) for b in range(len(bones))]
    turns = [bool(np.ptp(local[:, b, 3:7], axis=0).max() > 1e-4) for b in range(len(bones))]
    # Scale: x alone in the rows (4 bytes) unless y or z change too (12 bytes); constants of all three are in the table.
    wide = [bool(np.ptp(local[:, b, 8:10], axis=0).max() > 1e-3) for b in range(len(bones))]    # y or z changes: rows of three
    grows = [w or bool(np.ptp(local[:, b, 7]) > 1e-3) for b, w in enumerate(wide)]             # constant y, z live in the table
    at, table = 0, []
    where = {}
    for kind, wanted, size in (("t", moves, 12), ("s", grows, 4), ("q", turns, 8)):
        for b, yes in enumerate(wanted):
            where[kind, b] = at if yes else 0xFFFF
            at += (size * (3 if kind == "s" and wide[b] else 1)) if yes else 0
    for b in range(len(bones)):
        table.append(F.STORY_BONE.pack(*local[0, b, 3:7], *local[0, b, :3], *local[0, b, 7:10], where["q", b], where["t", b], where["s", b], int(wide[b])))
    rows = bytearray()
    for f in range(len(picked)):
        rows += b"".join(struct.pack("<3f", *local[f, b, :3]) for b, yes in enumerate(moves) if yes)
        rows += b"".join(struct.pack("<3f", *local[f, b, 7:10]) if wide[b] else struct.pack("<f", local[f, b, 7]) for b, yes in enumerate(grows) if yes)
        rows += b"".join(struct.pack("<4h", *_shorts(local[f, b, 3:7])) for b, yes in enumerate(turns) if yes)
    row = (model.encode(), check, len(bones), len(picked), TICK_RATE / step, at)
    rest = [(t, q) for _, _, t, q in bones]
    deviates = any(b < len(bones) and (np.abs(local[0, b, :3] - rest[b][0]).max() > 1e-3 or abs(float(local[0, b, 3:7] @ (rest[b][1] / np.linalg.norm(rest[b][1])))) < .99999 or
                                       np.abs(local[0, b, 7:10] - 1).max() > 1e-3) for b in range(len(bones)))
    root_array = np.frombuffer(bytes(roots), dtype=np.dtype([("t", "<f4", 3), ("q", "<i2", 4)]))
    root_moves = bool(len(picked) > 1 and (np.ptp(root_array["t"], axis=0).max() > 1e-4 or np.ptp(root_array["q"], axis=0).max() > 2))
    return row, b"".join(table) + bytes(roots) + bytes(rows), dict(root=name, model=model, frames=len(picked), bones=len(bones),
        still=len(bones) - sum(map(any, zip(moves, turns, grows))), absent=sorted(absent), wide=sum(wide),
        bones_move=any(moves) or any(turns) or any(grows), bones_differ=bool(deviates), root_moves=root_moves,
        root_pose=(*(float(v) for v in root_array["t"][0]), *(float(v) / 32767 for v in root_array["q"][0])),
        bytes=len(rows) + len(roots) + F.STORY_BONE.size * len(bones))


def spoken(game: Path) -> dict[int, str]:
    """TalkParam row -> its line."""
    from .gameparam import scan_gameparam
    from .gameplay.sources import Sources, fmg_tables
    tables, _ = scan_gameparam(game)
    lines = fmg_tables(Sources.open(game))[0]["Conversation"]
    return {rid: lines.get(int(r["msgId"]), "") for rid, r in tables["TalkParam"].rows.items()}


class _Maps:
    """The map files (MSB) a scene's parts live in: its own and the ones its prefixed parts (`A10B01_`) name."""

    def __init__(self, game: Path):
        self.game, self.loaded = game, {}

    def parts(self, area_block: tuple[int, int]) -> dict:
        if area_block not in self.loaded:
            from soulstruct.darksouls1r.maps import MSB

            from .gamedir import map_file
            path = self.game / map_file(f"m{area_block[0]:02d}_{area_block[1]:02d}_00_00")
            if not path.is_file():
                self.loaded[area_block] = None
            else:
                msb = MSB.from_path(path)
                self.loaded[area_block] = dict(
                    o={p.name: p for p in list(msb.objects) + list(msb.dummy_objects)}, m={p.name: p for p in msb.map_pieces},
                    c={p.name: p for p in list(msb.characters) + list(msb.dummy_characters)},
                    h={p.name: p for p in msb.collisions})
        return self.loaded[area_block]


def find_model(model: str, map_dir: Path, siblings: Path | None = None, made: Path | None = None) -> Path | None:
    """The converted skeleton of an object model: in the map's own folders, else a sibling map's. `made`: this map's folder of
    the scenes' own models (story_props), when they are written elsewhere."""
    folders = [f for f in (map_dir, made) if f]
    for around in (siblings or map_dir.parent, made and made.parent):
        folders += sorted(p for p in around.glob("m*_*_*_*") if p not in folders) if around else ()
    for base in folders:
        for sub in ("objs", "cinematics", "chars"):
            if (base / sub / model / f"{model}.dsa").is_file():
                return base / sub / model / f"{model}.dsa"
    return None


def _bones_vary(frames) -> bool:
    """Whether any bone of a part moves against its root during the cut (needs no skeleton)."""
    first = frames[0].bone_transforms
    for frame in frames[1:]:
        for name, t in frame.bone_transforms.items():
            o = first.get(name)
            if o is None:
                continue
            q, p = t.rotation, o.rotation
            if np.abs(np.array(tuple(t.translation)) - np.array(tuple(o.translation))).max() > 5e-4 or \
                    abs(q.x * p.x + q.y * p.y + q.z * p.z + q.w * p.w) < .99999 or \
                    np.abs(np.array(tuple(t.scale)) - np.array(tuple(o.scale))).max() > 1e-3:
                return True
    return False


# Where the coordinates of a map's scenes start (raw MSB space); everywhere else they are the map's own. Evidence: the collision
# parts (`h`) of the scenes stand at their MSB place less this, in every scene of the map (120110 7 of 7, 130100 6 of 6, 170010
# 7 of 7, 110035 5 of 5); `agreement` counts them again at each conversion.
ORIGIN = {(11, 0): (0., 0., 1000.), (12, 1): (700., -300., 900.), (13, 0): (46., -105., 182.), (13, 1): (46., -105., 182.),
          (17, 0): (19., 63., -119.)}

# A scene told in the coordinates of one building: where that stands (raw MSB place, degrees about y). 170000: all six pieces of
# the hall (m2490B0 to m2530B0) are at zero in the scene and at (209, 373, 621) turned by 135 in the MSB; the player and the
# door o7500 then come to regions 1702800/1702801 and to the door's own place.
OWN_PLACE = {170000: ((209., 373., 621.), 135)}


def _raw_turned(degrees: float, t) -> np.ndarray:
    return np.array(mirror_t(tuple(turned(degrees, mirror_t(tuple(t)))[0])), float) if degrees else np.array(tuple(t), float)


def agreement(full: dict, maps: "_Maps", origin, turn=0) -> tuple[int, int]:
    """Collisions, pieces and objects of a cut that start within a metre of their MSB place, and all that are in the MSB."""
    near = total = 0
    for kind, frames, name, ab in full.values():
        table = maps.parts(ab) if kind in "hmo" else None
        found = table[kind].get(name) if table else None
        if found is not None and frames:
            total += 1
            off = np.array(tuple(found.translate), float) - _raw_turned(turn, frames[0].root_motion.translation) - origin
            near += float(np.abs(off).max()) < 1.
    return near, total


def scenery(parts: dict, own: tuple[int, int]) -> tuple[int, dict]:
    """Which map's scenery a cut shows, from its map pieces (a cut with none shows the map it is played in).
    -> (area*100+block of another map or 0, pieces per map)."""
    count: dict[tuple[int, int], int] = {}
    for kind, _, _, ab in parts.values():
        if kind == "m":
            count[ab] = count.get(ab, 0) + 1
    if not count or own in count:
        return 0, count
    other = max(sorted(count), key=count.get)
    return other[0] * 100 + other[1], count


def encode(game: Path, scene: int, map_id: str, map_dir: Path, player: Path, lines=None, siblings: Path | None = None,
           made: Path | None = None) -> tuple[bytes, dict]:
    from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoAnimationHKX

    binder, tae = _timeline(game, scene)
    maps = _Maps(game)
    area_block = int(map_id[1:3]), int(map_id[4:6])
    own = maps.parts(area_block)
    collisions = own["h"]
    skeletons, cuts, actors, props, cues, data, texts, notes = {}, [], [], [], [], bytearray(), bytearray(), []
    origin_notes = {}
    missing, skipped, prop_report, most = [], [], [], dict(people=0, marks=0, props=0, bones=0)
    loaded = {}
    for entry in sorted(binder.entries, key=lambda e: e.name.lower()):
        match = re.search(r"a(\d{4})\.hkx$", entry.name.lower())
        if match:
            hkx = RemoAnimationHKX.from_bytes(entry.data)
            loaded[int(match[1])] = (hkx, _parts_full(hkx, area_block))
    own_place, turn = OWN_PLACE.get(scene, (None, 0))
    start = mirror_t(own_place or ORIGIN.get(area_block, (0., 0., 0.)))
    for cut, (hkx, full) in loaded.items():
        elsewhere_map = scenery(full, area_block)[0]
        shown = (elsewhere_map // 100, elsewhere_map % 100) if elsewhere_map else area_block
        raw_origin = own_place or ORIGIN.get(shown, (0., 0., 0.))
        agree, total = agreement(full, maps, np.asarray(raw_origin), turn)
        origin = np.asarray(mirror_t(tuple(raw_origin)), float)
        origin_notes[cut] = dict(origin=list(raw_origin), agree=agree, standing=total, map=shown[0] * 100 + shown[1])
        parts = {n: (k, f) for n, (k, f, _, _) in full.items()}
        groups = [0, 0, 0, 0]
        for name, (kind, _) in parts.items():
            if kind == "h" and name in collisions:
                groups = [a | int(b) for a, b in zip(groups, collisions[name].display_groups.to_uints())]
        elsewhere, pieces = scenery(full, area_block)
        if scene in LANDS:
            lands, last, floor = LANDS[scene]
            begins = next(m for m, scenes in SCENES.items() if scene in scenes)
            played = lands if cut in last else begins
            elsewhere = 0 if played == map_id else int(played[1:3]) * 100 + int(played[4:6])
            if played == lands == map_id:
                groups = [int(b) for b in collisions[floor].display_groups.to_uints()]
        first_actor, first_cue, first_prop, rows, prows = len(actors), len(cues), len(props), {}, {}
        people = sorted(n for n in parts if parts[n][0].startswith("c"))
        for name in people:
            model = name.split("_")[0]
            path = (player if model == "c0000" else map_dir / "chars" / model) / f"{model}.dsa"
            if not path.is_file() and model != "c0000":            # story_props.PEOPLE
                path = (made or map_dir) / "cinematics" / model / f"{model}.dsa"
            if not path.is_file():
                if (scene, model) not in [(m["scene"], m["model"]) for m in missing]:
                    missing.append(dict(scene=scene, model=model, first_cut=cut, parts=[name]))
                else:
                    next(m for m in missing if m["scene"] == scene and m["model"] == model)["parts"].append(name)
                continue
            if model not in skeletons:
                skeletons[model] = skeleton(path)
            try:
                rows[name] = actor(name, model, parts[name][1], STEP.get(name, OTHERS), *skeletons[model], origin=origin, turn=turn)
            except ValueError as why:
                skipped.append(dict(scene=scene, cut=cut, part=name, why=str(why)))
        for name, (kind, frames, own_name, ab) in full.items():
            if kind != "o" and (kind != "m" or np.ptp([tuple(f.root_motion.translation) for f in frames], axis=0).max() < .05):
                continue                               # a piece that stands is the map's own; none of the game's scenes moves one
            table = maps.parts(ab)
            found = table[kind].get(own_name) if table else None
            entity = int(getattr(found, "entity_id", -1)) if found is not None and kind == "o" else -1
            if entity < -1:
                entity = -1
            model = found.model.name if found is not None and found.model is not None else own_name.split("_")[0]
            if len(own_name) > 15 or len(model) > 7:
                raise ValueError(f"{scene}/{cut}: part name {own_name} does not fit")
            # An object's root is a place (of the scene's coordinates, `origin` on); a map piece's is a change of its own place.
            at, by = (origin, turn) if kind == "o" else (np.zeros(3), 0)
            placed = np.array(mirror_t(tuple(found.translate)), float) if found is not None and kind == "o" else None
            first_pose, first_turn = _pose(frames[0].root_motion)
            if by:
                first_pose, first_turn = turned(by, first_pose, first_turn)
            displaced = placed is not None and float(np.abs(placed - (first_pose + at)).max()) > .2
            changed = kind == "m" and (float(np.abs(first_pose).max()) > 1e-3 or float(np.abs(first_turn[:3]).max()) > 1e-4)
            varies = len(frames) > 1 and (_bones_vary(frames) if kind == "o" else False)
            path = find_model(model, map_dir, siblings, made) if kind == "o" and frames[0].bone_transforms else None
            try:
                row, blob, note = actor(own_name, model, frames, OTHERS, *(skeleton(path) if path else ((), 0)), origin=at, turn=by)
            except ValueError as why:                  # none of its bones is in the model: the root alone
                prop_report.append(dict(scene=scene, cut=cut, part=name, model=model, lost=str(why)))
                path = None
                row, blob, note = actor(own_name, model, frames, OTHERS, origin=at, turn=by)
            moving = note["root_moves"] or displaced or changed or note["bones_move"] or note["bones_differ"] or (varies and not path)
            if kind == "o" and frames[0].bone_transforms and not path and varies:
                prop_report.append(dict(scene=scene, cut=cut, part=name, model=model, lost="bones move, no converted skeleton: root only"))
            if not moving:
                continue
            if path and not (note["bones_move"] or note["bones_differ"]):    # the bones stand as the model has them: root only
                row, blob, note = actor(own_name, model, frames, OTHERS, origin=at, turn=by)
            prows[name] = (row, blob, dict(note, part=own_name, model=model, kind=kind, entity=entity, map=ab[0] * 100 + ab[1],
                                           found=found is not None, displaced=displaced, other_map=ab != area_block))
        events = sorted((e for a in tae.animations if a.animation_id == cut for e in a.events if e.event_type in EVENT),
                        key=lambda e: (e.start_time, e.event_type, e.data))
        for e in events:
            kind = EVENT[e.event_type]
            if kind == EFFECT:
                effect, _, mark = struct.unpack_from("<3i", e.data)
                if MARKS.get(mark) in parts and MARKS[mark] not in rows:
                    rows[MARKS[mark]] = actor(MARKS[mark], "", parts[MARKS[mark]][1], OTHERS, origin=origin, turn=turn)
        order = list(rows)
        n_people = sum(1 for r in rows.values() if r[0][2])
        if n_people > MAX_ACTORS or len(rows) - n_people > MAX_MARKS or len(prows) > MAX_PROPS:
            raise ValueError(f"{scene}/{cut}: {n_people} people, {len(rows) - n_people} marks, {len(prows)} props")
        for name in order:
            row, blob, note = rows[name]
            data += bytes(-len(data) % 4)
            actors.append((*row, len(data)))
            data += blob
            notes.append(dict(note, cut=cut))
        for name, (row, blob, note) in prows.items():
            data += bytes(-len(data) % 4)
            model, check, bones, frames_n, rate, stride = row
            props.append((note["part"].encode(), model if bones else b"", note["entity"], note["map"],
                          F.STORY_PROP_OBJECT if note["kind"] == "o" else F.STORY_PROP_PIECE, check, bones, frames_n, rate, stride, len(data)))
            data += blob
            prop_report.append(dict(scene=scene, cut=cut, part=note["part"], map=note["map"], entity=note["entity"], kind=note["kind"],
                                    bones=bones, frames=frames_n, root_moves=note["root_moves"], bones_move=note["bones_move"],
                                    displaced=note["displaced"], in_msb=note["found"], bytes=note["bytes"]))
        for e in events:
            kind = EVENT[e.event_type]
            key = ident = 0
            link = 0xFFFFFFFF
            if kind == EFFECT:
                ident, _, mark = struct.unpack_from("<3i", e.data)
                if MARKS.get(mark) not in rows:
                    notes.append(dict(cut=cut, effect=ident, mark=mark, left="its mark is not known"))
                    continue
                key, link = effect_key(scene, ident, mark), first_actor + order.index(MARKS[mark])
            elif kind == TEXT:
                ident, = struct.unpack_from("<i", e.data)
                link = len(texts)
                texts += " ".join((lines or {}).get(ident, "").split()).encode() + b"\0"
            cues.append((kind, key, ident, float(e.start_time), float(e.end_time), link))
        duration = float(hkx.animation_container.hkx_animation.duration)
        flags = F.STORY_CUT_ELSEWHERE if elsewhere else 0
        cuts.append((cut, duration, first_actor, len(actors) - first_actor, first_cue, len(cues) - first_cue,
                     first_prop, len(props) - first_prop, flags, elsewhere, *groups))
        most.update(people=max(most["people"], n_people), marks=max(most["marks"], len(rows) - n_people), props=max(most["props"], len(prows)),
                    bones=max([most["bones"], *(r[0][2] for r in rows.values()), *(r[0][2] for r in prows.values())]))
    if not cuts or len(cuts) > MAX_CUTS:
        raise ValueError(f"{scene}: {len(cuts)} cuts")
    # Port policy: a cut that names no collision (11 of 120100's 12) shows what the scene's other cuts show, not an empty sky.
    named = [c[-4:] for c in cuts if any(c[-4:])]
    if named:
        union = tuple(int(np.bitwise_or.reduce([n[i] for n in named])) for i in range(4))
        cuts = [c if any(c[-4:]) else (*c[:-4], *union) for c in cuts]
    data += bytes(-len(data) % 4)
    texts += bytes(-len(texts) % 4)
    models = {a[0].rstrip(b"\0") for a in actors if a[2]} | {p[1].rstrip(b"\0") for p in props if p[6]}
    if len(models) > MAX_MODELS:
        raise ValueError(f"{scene}: {len(models)} models")
    body = b"".join([F.STORY_CUT.pack(*c) for c in cuts] + [F.STORY_ACTOR.pack(*a) for a in actors] +
                    [F.STORY_PROP.pack(*p) for p in props] + [F.STORY_CUE.pack(*c) for c in cues]) + bytes(data) + bytes(texts)
    head = F.STORY_HEADER.pack(b"DST1", F.STORY_VERSION, len(cuts), len(actors), len(cues), len(props), turn, scene, len(data), len(texts),
                               zlib.crc32(body) & 0xFFFFFFFF, *start)
    if len(head) + len(body) > MAX_BYTES:
        raise ValueError(f"{scene}: {len(head) + len(body)} bytes")
    return head + body, dict(
        scene=scene, map=map_id, bytes=len(head) + len(body), cues=len(cues), most=dict(most, models=len(models)), models=sorted(m.decode() for m in models),
        cuts=[dict(cut=c[0], seconds=round(c[1], 3), elsewhere=c[9], origin=origin_notes[c[0]], groups=[hex(g) for g in c[10:]]) for c in cuts],
        parts=notes, props=prop_report, missing_models=missing, skipped=skipped)


def convert(game: Path, map_id: str, map_dir: Path, player: Path, out_dir: Path | None = None, siblings: Path | None = None) -> list[dict]:
    """`out_dir`: where the files go (the map folder); `map_dir`/`siblings` are read for the models."""
    reports, lines = [], spoken(game) if scenes_of(map_id) else {}
    out_dir = out_dir or map_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    for scene in scenes_of(map_id):
        try:
            data, report = encode(game, scene, map_id, map_dir, player, lines, siblings, out_dir)
        except Exception as why:                       # one scene never stops the others; the report says what it was
            reports.append(dict(scene=scene, map=map_id, error=f"{type(why).__name__}: {why}"))
            continue
        files = {"dst": data}
        for suffix, make in (("dcc", lambda: export_camera_binder(scene_file(game, scene))[0]),
                             ("dcs", lambda: export_cues(scene_file(game, scene)))):
            try:                                       # the camera and the sounds are the other exporters': what they refuse is reported
                made = make()
                files[suffix], report["sounds"] = (made[0], made[1]) if suffix == "dcs" else (made, report.get("sounds"))
            except Exception as why:
                report[suffix + "_error"] = f"{type(why).__name__}: {why}"
        for suffix, blob in files.items():
            (out_dir / f"cutscene_{scene}.{suffix}").write_bytes(blob)
        reports.append(report)
    return reports


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True)
    ap.add_argument("--player", type=Path, required=True, help="folder with the player's c0000.dsa")
    ap.add_argument("--report", type=Path)
    ap.add_argument("--out-dir", type=Path, help="write the files here instead of into --map-dir")
    ap.add_argument("--siblings", type=Path, help="folder of the other converted maps (object skeletons); default: next to --map-dir")
    a = ap.parse_args(argv)
    reports = convert(a.game_dir, a.map, a.map_dir, a.player, a.out_dir, a.siblings)
    if a.report:
        a.report.write_text(json.dumps(reports, indent=1) + "\n")
    print(json.dumps([dict(scene=r["scene"], cuts=len(r.get("cuts", ())), bytes=r.get("bytes"), error=r.get("error")) for r in reports]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
