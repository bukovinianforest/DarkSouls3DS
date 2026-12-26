"""MSB objects the map's event script or an ObjAct changes: what is done to each, and how each one is exported.

Three kinds, decided from the object's own files and the instructions that name it:

- barrier: no mesh (an invisible wall, the fog walls): a collision part the runtime switches with the object's state;
- actor: a mesh that is hidden, shown, broken or animated: an instance of `objs/<model>/<model>.dsa` left out of the
  static scene, with its own collision part;
- everything else the script only looks at (ladders, bonfires, statues, sounds) stays static.

The runtime binds both kinds by part name through `events.dsq` (gameplay.map_events).
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

from . import animated_objects as AO
from . import emevd as V
from . import lifts as L

SWITCHES = {(2005, 1), (2005, 2), (2005, 3), (2005, 8), (2005, 11)}      # destroy, restore, state, destroyed, move
ANIMATES = {(2003, 1), (2003, 18), (2003, 44), (2003, 46), (2005, 7)}    # clips, end of a clip
NEEDS_MESH = SWITCHES | ANIMATES

# The altar's level stones. An object is lit like a person, by its zone and the lamps around its middle: 1.9 on what faces
# up here, more than the display has, while the game's formula (source_look, LightBank 10 of the part) gives 1.14.
LEVEL_SHARE = 0.6
LEVEL_STONE = {"o8310": (b"Material #0", b"Material #163"), "o8311": (b"Material #174",),
               "o8312": (b"Material #0", b"Material #163", b"Material #174")}


@dataclass
class Use:
    part: str
    kinds: set[tuple[int, int]] = field(default_factory=set)
    clips: set[int] = field(default_factory=set)
    dummies: set[int] = field(default_factory=set)
    acts: list = field(default_factory=list)       # MSB ObjActs on this part
    swing: float = 0.0                             # metres its own clip takes it about (lifts.swing): no floor, no wall

    @property
    def scripted(self) -> bool:
        return bool(self.acts or self.kinds & NEEDS_MESH)


def act_param(act, rows: dict) -> tuple[int, dict | None]:
    """ObjActParam row of an MSB ObjAct: its own id, or the model number when it names none."""
    part = act.obj_act_part
    row = int(act.obj_act_param_id)
    if row < 0 and part is not None:
        row = int(part.model.name[1:])
    return row, rows.get(row)


ACT_ONCE, ACT_DOOR, ACT_LOOP = range(3)     # MSB ObjAct state: ObjActOneState, ObjActDoorState, ObjActOneLoopState


def act_dummies(act, row: dict) -> set[int]:
    """The dummies an ObjAct uses. A door has two sides (0x315FD0, 0x316020): its handle dummy n with the place n + 20
    the player is moved to, and n + 1 with n + 21."""
    n = int(row["objDummyId"])
    return {n, n + 1, n + 20, n + 21} if int(act.obj_act_state) == ACT_DOOR else {n}


def act_player_clips(act, row: dict) -> set[int]:
    """The player's clips of an ObjAct; a door's are playerAnimId from side n + 1 and + 2 from side n (0x315ED0)."""
    clip = int(row["playerAnimId"])
    return {clip, clip + 2} if int(act.obj_act_state) == ACT_DOOR else {clip}


def uses(msb, instances: list[V.Instance], events: dict[int, V.Event], act_rows: dict, obj_dir: Path) -> dict[str, Use]:
    """Part name -> what the running events and the ObjActs do to it. An object whose own clip carries people round
    (lifts.carries_round) or swings it about (lifts.swing) counts as animated by the map itself."""
    by_entity = {int(o.entity_id): o for o in msb.objects if int(getattr(o, "entity_id", -1)) > 0}
    out: dict[str, Use] = {}

    def use(part) -> Use:
        return out.setdefault(part.name, Use(part.name))

    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            for at, what in V.ENTITIES.get(i.kind, ()):
                part = by_entity.get(i.int(at)) if what in ("object", "any") else None
                if part is not None:
                    use(part).kinds.add(i.kind)
            if i.kind in V.CLIPS:
                at, clips = V.CLIPS[i.kind]
                part = by_entity.get(i.int(at))
                if part is not None:
                    use(part).clips.update(c for o in clips if (c := i.int(o)) >= 0)
            if i.kind in V.DUMMIES:
                at, where, code = V.DUMMIES[i.kind]
                part = by_entity.get(i.int(at))
                if part is not None:
                    dummy = i.int(where) if code == "i" else int.from_bytes(i.args[where:where + 2], "little", signed=True)
                    if dummy >= 0:
                        use(part).dummies.add(dummy)
            if i.kind in ((3, 18), (3, 19)) and i.int(36) in by_entity:
                use(by_entity[i.int(36)]).dummies.update(V.LINE_DUMMIES)
    for act in msb.obj_acts:
        if act.obj_act_part is None:
            continue
        u = use(act.obj_act_part)
        u.acts.append(act)
        row = act_param(act, act_rows)[1]
        if row is not None:
            u.clips.add(int(row["objAnimId"]))
            u.dummies.update(act_dummies(act, row))
    for part in msb.objects:
        clip = int(getattr(part, "default_animation", -1))
        if clip < 0 or part.model is None:
            continue
        still = part.name not in out or not out[part.name].scripted
        if still and unscaled(part):
            if L.carries_round(obj_dir, part.model.name, clip):
                use(part).kinds.add((2003, 1))
            elif swing := L.swing(obj_dir, part.model.name, clip):
                use(part).kinds.add((2003, 1))
                use(part).swing = swing if not L.groups(obj_dir, part.model.name, (clip,))[0] else 0.0
        if part.name in out:
            out[part.name].clips.add(clip)
    return out


def map_uses(game: Path, map_id: str, msb, act_rows: dict) -> dict[str, Use]:
    events = V.load(V.script_path(game, map_id))
    return uses(msb, V.instances(events), events, act_rows, Path(game) / "obj")


def _binder(obj_dir: Path, model: str):
    from soulstruct.containers import Binder, TPF
    entries = {e.name.replace("\\", "/").split("/")[-1].lower(): e
               for e in Binder.from_path(obj_dir / f"{model}.objbnd.dcx").entries}
    return entries, TPF


def unscaled(part) -> bool:
    return all(abs(float(s) - 1.0) < 1e-4 for s in getattr(part, "scale", (1.0, 1.0, 1.0)))


def plan(msb, obj_dir: Path, used: dict[str, Use], warn) -> tuple[dict, dict[str, tuple], dict]:
    """(model -> (binders, clip ids, parts) of the actors, every scripted object that needs its own collision part ->
    its moving parts (lifts.Group), report; its `free` parts have no collision). `binders.static_pose` marks a model without clips: it is shown in its bind
    pose."""
    from types import SimpleNamespace
    from soulstruct.flver import FLVER
    models: dict[str, list] = {}
    for part in msb.objects:
        if part.model is not None and part.name in used and used[part.name].scripted:
            models.setdefault(part.model.name, []).append(part)
    actors, collide, report = {}, {}, {}
    for model, parts in sorted(models.items()):
        try:
            entries, TPF = _binder(obj_dir, model)
            body = entries.get(f"{model}.flver") or next((e for n, e in entries.items() if n.endswith(".flver")), None)
            flver = FLVER.from_bytes(body.data) if body is not None else None
            if flver is None or not flver.meshes:
                collide.update((p.name, ()) for p in parts)
                report[model] = dict(kind="barrier", parts=[p.name for p in parts])
                continue
            placed = [p for p in parts if unscaled(p)]
            for p in parts:
                if not unscaled(p):
                    warn(f"scripted object {p.name}: scaled; kept static")
            if not placed:
                continue
            wanted = sorted({c for p in placed for c in used[p.name].clips})
            if any(n.endswith(".anibnd") for n in entries):
                binders = AO.load_object_binders(obj_dir, model)
                # Until a clip plays, an object stands as its FLVER is built: the skeleton's reference pose can be another one
                # (o1560: the pieces of a lamp post lie 1-2 m higher in it).
                binders.flver_reference_pose = True
                have = {AO._anim_id(e.name) for e in binders.anibnd.entries if e.name.lower().endswith(".hkx")
                        and "skeleton" not in e.name.lower()} - {None}
                clips = tuple(c for c in wanted if c in have) or tuple(sorted(have)[:1])
            else:
                binders, have, clips = None, set(), ()
            if not clips:
                binders = SimpleNamespace(model=model, flver=bytes(body.data), anibnd=SimpleNamespace(entries=[]),
                                          tpfs=[TPF.from_bytes(e.data) for n, e in entries.items() if n.endswith(".tpf")])
            missing = [c for c in wanted if c not in have]
            actors[model] = (binders, clips, placed)
            report[model] = dict(kind="actor", parts=[p.name for p in placed], clips=list(clips), missing_clips=missing,
                                 breakable=any(n.startswith(f"{model}_1.") for n in entries))
            for p in placed:
                collide[p.name], refused = L.groups(obj_dir, model, used[p.name].clips)
                if collide[p.name]:
                    report[model].setdefault("moving", {})[p.name] = [
                        dict(bodies=list(g.bodies), travel=[round(g.low, 2), round(g.high, 2)], gate=g.gate) for g in collide[p.name]]
                if refused:
                    report[model]["not_moving"] = refused
                if used[p.name].swing:
                    report[model].setdefault("free", {})[p.name] = round(used[p.name].swing, 2)
        except Exception as ex:  # one broken object must not abort the map
            warn(f"scripted object {model}: kept static ({type(ex).__name__}: {ex})")
            report[model] = dict(kind="failed", reason=f"{type(ex).__name__}: {ex}")
    return actors, collide, report


def runtime_rotation(part) -> list[float]:
    """Unit quaternion (x, y, z, w) of an MSB part's full rotation in the runtime basis."""
    import numpy as np
    from . import coords
    from .character import quat_from_matrix
    linear, _ = coords.msb_matrix((0, 0, 0), part.rotate)
    mirror = np.diag(coords.MIRROR)
    return [float(v) for v in quat_from_matrix(mirror @ linear @ mirror)]


def dummy_points(flver_bytes: bytes, wanted: set[int]) -> dict[int, tuple[list[float], list[float], str]]:
    """Object-local position and forward (runtime basis) of the named dummies, through their bind-pose parent bone, and
    the bone they follow: the attach bone, or without one the parent bone in its current pose (KB 309). The first dummy of
    an id wins, as in the runtime's own lookups."""
    import numpy as np
    from soulstruct.flver import FLVER
    from . import coords
    from .character import mat4
    flver = FLVER.from_bytes(flver_bytes)
    bones = flver.get_bone_tree().get_bone_armature_space_transforms() if flver.bones else []
    out = {}
    for d in flver.dummies:
        ref = int(d.reference_id)
        if ref not in wanted or ref in out:
            continue
        pos, fwd = np.array([float(v) for v in d.translate]), np.array([float(v) for v in d.forward])
        pb = d.parent_bone_index
        if pb is not None and 0 <= pb < len(flver.bones):
            t, r, s = bones[pb]
            m = mat4(list(t), r[:, :], list(s))
            pos, fwd = m[:3, :3] @ pos + m[:3, 3], m[:3, :3] @ fwd
        pos, fwd = pos * coords.MIRROR, fwd * coords.MIRROR
        n = float(np.linalg.norm(fwd))
        follows = d.attach_bone_index if d.attach_bone_index is not None and d.attach_bone_index >= 0 else pb
        out[ref] = (pos.tolist(), (fwd / n if n > 1e-6 else np.array([0.0, 0.0, 1.0])).tolist(),
                    flver.bones[follows].name if follows is not None and 0 <= follows < len(flver.bones) else "")
    return out
