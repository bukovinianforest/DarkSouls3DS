"""Objects whose clips carry their collision straight up and down: lifts, sinking gates, rising bridges.

An object's physics file names every rigid body after the bone it follows. For the clips the map's script and ObjActs
play, `groups` sorts the bodies by where their bone goes:

- the same height at every key and nothing else: one moving floor (or gate), a collision part of its own that the
  runtime keeps at the bone's height (CollisionWorld::setVerticalOffset);
- the same height, but the bone also slides or turns away in some clip (the doors and the lever of a lift cage):
  a part of its own too, that blocks only while the bone is in its closed place (`gate`);
- everything else keeps standing where it is (`scripted_objects`' own part, switched by the clip's end pose).

A walkway that turns about an upright axis as one piece, rising (the bridge of Anor Londo o5611) or not (the stairs of
the Duke's Archives, o7231), is one part with everything on it (`spins`, CollisionWorld::setPartTurn); any other object that
lifts and turns a walkway is refused. Heights and places are offsets from the bone's bind pose, the pose the parts are exported in.

A belt (Blighttown's water wheel o4000) carries its floors round and round: up one straight side, over the top and down
the other. Every floor becomes one part per side, level as it is there, that stands only while its bone passes that side
(`belt`, `turned` on the side where the bone hangs upside down). What travels between the floors is a wall that never
ends: one still box per side (`box`).

`swing` finds what else the map keeps in motion by itself (the pendulums of Sen's Fortress o5000): it blocks nobody.
"""
from __future__ import annotations

import functools
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import animated_objects as AO, object_collision as OC

RIDES_M = 1.0          # a body that never leaves its height by more (a chest lid) stays part of the object
SAME_M = 0.15          # bodies closer than this at every key ride together (a pressure plate on its platform)
STRAIGHT_M, STRAIGHT_DEG = 0.15, 5.0
WALKWAY_M = 3.0        # a turning body this wide both ways is a floor people walk on, not a gate
LEVEL = 0.9962          # cosine of the 5 degrees within which a side of a belt is straight
STAND = 0.8660          # cosine of the 30 degrees up to which its floors carry somebody (kBeltLevel of the runtime)
SPIN_M, SPIN_SAME, SPIN_UPRIGHT = 0.05, 0.005, 0.9999   # a walkway that turns as one piece may differ by this much
SWINGS_M = 0.5         # a clip of the map itself that takes no bone further is a pose or a flutter
MOST_GROUPS = 6        # more moving parts than any lift has: an object falling apart


@dataclass(frozen=True)
class Group:
    bone: str                  # the bone its height is read from
    bodies: tuple[str, ...]
    low: float                 # lowest and highest offset over every played clip, the bind pose (0) included
    high: float
    gate: bool
    belt: bool = False
    turned: bool = False
    pose: tuple | None = None  # belt: (3 x 3 rows, place) of its bodies, at the bind height of the bone
    box: tuple | None = None   # belt: ((lowest corner), (highest corner)), a wall in place of its bodies
    spins: bool = False        # turns about the upright axis of its bone too


def part_name(part: str, k: int) -> str:
    return f"{part}_L{k}"


def _frames(anibnd, wanted):
    """Every key of the wanted clips: [(bone name, its object-space 4 x 4 matrix)]."""
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX
    skeleton = next((e for e in anibnd.entries if "skeleton" in e.name.lower() and e.name.lower().endswith(".hkx")), None)
    if skeleton is None:
        return
    bones = skeleton.to_binary_file(SkeletonHKX).skeleton.bones
    parents = [b.parent.index if b.parent is not None else -1 for b in bones]

    def matrix(t) -> np.ndarray:
        x, y, z, w = t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w
        m = np.eye(4)
        m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        m[:3, 3] = list(t.translation)
        return m

    for e in sorted(anibnd.entries, key=lambda e: e.name):
        name = e.name.lower()
        clip = AO._anim_id(e.name) if name.endswith(".hkx") and "skeleton" not in name else None
        if clip is None or clip not in wanted:
            continue
        ac = e.to_binary_file(AnimationHKX).animation_container
        try:
            ac.hkx_animation
        except ValueError:
            continue                                     # an empty clip
        tracked = list(ac.get_track_bone_indices())
        for frame in (ac if ac.is_interleaved else ac.to_interleaved_container()).interleaved_data:
            local = {bone: matrix(frame[t]) for t, bone in enumerate(tracked)}
            world = []
            for i, bone in enumerate(bones):
                m = local.get(i, np.eye(4))
                world.append(world[parents[i]] @ m if parents[i] >= 0 else m)
            yield [(bone.name, m) for bone, m in zip(bones, world)]


def _tracks(anibnd, bind: dict[str, np.ndarray], wanted) -> tuple[dict[str, np.ndarray], dict[str, float]]:
    """bone -> (keys of all wanted clips, 3) offsets from its bind position; bone -> largest turn in degrees."""
    offsets, turns, first = {}, {}, {}
    for frame in _frames(anibnd, wanted):
        for name, m in frame:
            offsets.setdefault(name, []).append(m[:3, 3] - bind.get(name, m[:3, 3]))
            start = first.setdefault(name, m[:3, :3])
            cos = np.clip((np.trace(start.T @ m[:3, :3]) - 1) / 2, -1, 1)
            turns[name] = max(turns.get(name, 0.0), float(np.degrees(np.arccos(cos))))
    return {n: np.array(v) for n, v in offsets.items() if v and n in bind}, turns


def _bodies(physics) -> dict[str, tuple[np.ndarray, bool]]:
    """body name -> (its size in x, y, z, it is a cylinder: turning about its axis changes nothing)."""
    out = {}
    for system in physics.systems:
        for body in system.rigidBodies:
            pieces = [v for v, _f, _c in OC.shape_triangles(body.collidable.shape)]
            points = np.concatenate(pieces)
            round_ = all(n == "hkpCylinderShape" for n in OC.leaf_shape_names(body.collidable.shape))
            out[str(body.name)] = (points.max(0) - points.min(0), round_)
    return out


def _belt(anibnd, bind: dict[str, np.ndarray], clips, physics) -> tuple[Group, ...]:
    """The floors and the walls of an object whose one clip carries them round and back to where they began."""
    if len(clips) != 1:
        return ()
    tracks: dict[str, list[np.ndarray]] = {}
    for frame in _frames(anibnd, clips):
        for name, m in frame:
            if name in bind:
                tracks.setdefault(name, []).append(m)
    round_ = {}
    for name, keys in tracks.items():
        m = np.array(keys)
        if float(np.ptp(m[:, 1, 3])) > RIDES_M and float(np.abs(m[0] - m[-1]).max()) < SAME_M and \
                m[:, 1, 1].max() > LEVEL and m[:, 1, 1].min() < -LEVEL:
            round_[name] = m
    floors, walls = [], {1: [], -1: []}
    for system in physics.systems:
        for body in system.rigidBodies:
            name = str(body.name)
            if name not in round_:
                continue
            points = np.concatenate([v for v, _f, _c in OC.shape_triangles(body.collidable.shape)])
            size = np.ptp(points, axis=0)
            m = round_[name]
            for side in (1, -1):
                level = m[side * m[:, 1, 1] > LEVEL]
                if float(np.ptp(level[:, [0, 2], 3], axis=0).max()) > STRAIGHT_M:
                    return ()
                if min(size[0], size[2]) >= 1.0 and size[1] < 1.0:
                    at, ride = level[len(level) // 2], m[side * m[:, 1, 1] > STAND]
                    place = (float(at[0, 3]), float(bind[name][1]), float(at[2, 3]))
                    floors.append(Group(name, (name,), min(0.0, float(ride[:, 1, 3].min() - bind[name][1])),
                                        max(0.0, float(ride[:, 1, 3].max() - bind[name][1])), False, True, side < 0,
                                        (tuple(tuple(float(v) for v in row) for row in at[:3, :3]), place)))
                else:
                    for at in (level[0], level[-1], level[len(level) // 2]):
                        walls[side].append((name, points @ at[:3, :3].T + at[:3, 3]))
    if not floors:
        return ()
    out = sorted(floors, key=lambda g: (g.turned, g.bone))
    for side in (1, -1):
        if walls[side]:
            points = np.concatenate([p for _n, p in walls[side]])
            out.append(Group("", tuple(sorted({n for n, _p in walls[side]})), 0.0, 0.0, False, True, side < 0, None,
                             (tuple(points.min(0).tolist()), tuple(points.max(0).tolist()))))
    return tuple(out)


def _spin(anibnd, clips, names: set[str]) -> str:
    """The bone to read the motion of a walkway from, when the bones `names` go through the clips as one piece: up, down
    and round one upright axis through that bone. Empty: they do not."""
    first, lead = {}, ""
    for frame in _frames(anibnd, clips):
        now = {n: m for n, m in frame if n in names}
        if not first:
            first = {n: np.linalg.inv(m) for n, m in now.items()}
            lead = min(now, key=lambda n: (float(np.hypot(now[n][0, 3], now[n][2, 3])) > SPIN_M, n))
        moved = now[lead] @ first[lead]
        if moved[1, 1] < SPIN_UPRIGHT or np.abs(now[lead][[0, 2], 3] - np.linalg.inv(first[lead])[[0, 2], 3]).max() > SPIN_M:
            return ""
        for n, m in now.items():
            if np.abs(m @ first[n] - moved)[:3, :3].max() > SPIN_SAME or \
                    np.abs((m - moved @ np.linalg.inv(first[n]))[:3, 3]).max() > SPIN_M:
                return ""
    return lead


@functools.lru_cache(maxsize=None)
def _groups(obj_dir: Path, model: str, clips: frozenset[int]) -> tuple[tuple[Group, ...], str]:
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from soulstruct.havok.core import HKX
    entries = {e.name.replace("\\", "/").split("/")[-1].lower(): e
               for e in Binder.from_path(obj_dir / f"{model}.objbnd.dcx").entries}
    physics, body = entries.get(f"{model}.hkx"), entries.get(f"{model}.flver")
    anibnd = next((e for n, e in entries.items() if n.endswith(".anibnd")), None)
    if physics is None or body is None or anibnd is None or not clips:
        return (), ""
    flver = FLVER.from_bytes(body.data)
    poses = flver.get_bone_tree().get_bone_armature_space_transforms() if flver.bones else []
    bind = {b.name: np.array([float(v) for v in poses[i][0]]) for i, b in enumerate(flver.bones)}
    clips_of = Binder.from_bytes(anibnd.data)
    offsets, turns = _tracks(clips_of, bind, clips)
    riding = {n for n, o in offsets.items() if float(np.ptp(np.append(o[:, 1], 0.0))) > RIDES_M}
    if not riding and max(turns.values(), default=0.0) <= STRAIGHT_DEG:
        return (), ""
    try:
        shapes = HKX.from_bytes(physics.data).root.namedVariants[0].variant
        bodies = _bodies(shapes)
        if not riding:                                   # it only turns: a floor people ride, or a door like any other
            wide = any(min(size[0], size[2]) > WALKWAY_M and turns.get(name, 0.0) > STRAIGHT_DEG
                       for name, (size, _) in bodies.items())
            lead = _spin(clips_of, clips, set(bodies)) if wide and set(bodies) <= set(offsets) else ""
            return ((Group(lead, tuple(sorted(bodies)), 0.0, 0.0, False, spins=True),) if lead else ()), ""
        belt = _belt(clips_of, bind, clips, shapes) if max(turns.values()) > 90.0 else ()
    except OC.UnsupportedShape as ex:
        return (), f"unsupported shape {ex}"
    if belt:
        return belt, ""
    if len(bodies) == 1 and len(riding) == 1:            # the one body of o6410 is not named after its bone
        bone_of = dict.fromkeys(bodies, next(iter(riding)))
    else:
        bone_of = {b: b for b in bodies}
    kinds: list[tuple[str, list[str], bool]] = []
    for name, (size, round_) in sorted(bodies.items()):
        bone = bone_of[name]
        if bone not in riding:
            continue
        track = offsets[bone]
        slides = float(np.abs(track[:, [0, 2]]).max()) > STRAIGHT_M
        gate = slides or turns[bone] > STRAIGHT_DEG and not round_
        if gate and min(size[0], size[2]) > WALKWAY_M:
            lead = _spin(clips_of, clips, set(bodies)) if set(bodies) <= riding else ""
            if not lead:
                return (), f"turns the floor {name}"
            heights = offsets[lead][:, 1]
            return (Group(lead, tuple(sorted(bodies)), min(0.0, float(heights.min())), max(0.0, float(heights.max())), False,
                          spins=True),), ""
        for lead, names, other in kinds:
            if gate == other and float(np.abs(offsets[lead] - track)[:, [1] if not gate else [0, 1, 2]].max()) <= SAME_M:
                names.append(name)
                break
        else:
            kinds.append((bone, [name], gate))
    if len(kinds) > MOST_GROUPS:
        return (), f"falls apart into {len(kinds)} parts"
    # Floors first: a gate that never blocks a way matters less when the runtime runs out of moving parts.
    kinds.sort(key=lambda k: k[2])
    out = [Group(bone, tuple(names), min(0.0, float(offsets[bone][:, 1].min())), max(0.0, float(offsets[bone][:, 1].max())), gate)
           for bone, names, gate in kinds]
    return tuple(out), ""


def groups(obj_dir: Path, model: str, clips) -> tuple[tuple[Group, ...], str]:
    """(the moving parts of `model` over the played `clips`, why it has none although it moves)."""
    return _groups(Path(obj_dir), model, frozenset(int(c) for c in clips))


def carries_round(obj_dir: Path, model: str, clip: int) -> bool:
    """Whether the clip the map gives the object keeps carrying floors round (a belt)."""
    return any(g.belt for g in groups(obj_dir, model, (clip,))[0])


@functools.lru_cache(maxsize=None)
def _swing(obj_dir: Path, model: str, clip: int) -> float:
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    entries = {e.name.replace("\\", "/").split("/")[-1].lower(): e
               for e in Binder.from_path(obj_dir / f"{model}.objbnd.dcx").entries}
    body, anibnd = entries.get(f"{model}.flver"), next((e for n, e in entries.items() if n.endswith(".anibnd")), None)
    if body is None or anibnd is None:
        return 0.0
    flver = FLVER.from_bytes(body.data)
    poses = flver.get_bone_tree().get_bone_armature_space_transforms() if flver.bones else []
    bind = {b.name: np.array([float(v) for v in poses[i][0]]) for i, b in enumerate(flver.bones)}
    tracks = _tracks(Binder.from_bytes(anibnd.data), bind, frozenset((clip,)))[0].values()
    if max((float(np.ptp(o, axis=0).max()) for o in tracks), default=0.0) < SWINGS_M:
        return 0.0                                       # a pose of its own, not a motion
    return max(float(np.linalg.norm(o, axis=1).max()) for o in tracks)


def swing(obj_dir: Path, model: str, clip: int) -> float:
    """How far from its bind place the clip the map gives the object takes a bone, 0: it does not move about."""
    return _swing(Path(obj_dir), model, clip)


def standing(obj_dir: Path, model: str, clips) -> set[str] | None:
    """The bodies that stay where they are while the others move; None: nothing moves, the object is one body."""
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX
    moving = {b for g in groups(obj_dir, model, clips)[0] for b in g.bodies}
    if not moving:
        return None
    entry = next(e for e in Binder.from_path(Path(obj_dir) / f"{model}.objbnd.dcx").entries
                 if e.name.replace("\\", "/").split("/")[-1].lower() == f"{model}.hkx")
    physics = HKX.from_bytes(entry.data).root.namedVariants[0].variant
    return {str(b.name) for system in physics.systems for b in system.rigidBodies} - moving


def travel(events: bytes) -> dict[bytes, tuple[float, float]]:
    """Collision part -> (lowest, highest) offset of every moving part an events.dsq names. Not those that turn: queries
    look for them where they were loaded (CollisionWorld::setPartTurn)."""
    from . import formats as F
    rows = F.read_container(events, F.EVENT_MAGIC, F.EVENT_VERSION).section("LIFT", F.EVENT_LIFT)
    return {r[4].rstrip(b"\0"): (r[1], r[2]) for r in rows if not r[3] & F.EVENT_LIFT_SPINS}
