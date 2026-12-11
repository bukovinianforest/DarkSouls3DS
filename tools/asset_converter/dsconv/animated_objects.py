"""Animated MSB objects (doors, gates): exported like skinned characters to objs/<model>/<model>.dsa so
the runtime can play their opening motion, and left out of the static scene geometry.

An object's binder holds its FLVER (rigid meshes bound to bones), its physics and a nested anibnd
(Skeleton.hkx, a00_NNNN.hkx clips). The clip layout differs per model (o8540: a00_0000 opens; the
double doors and the portcullis: a00_0000 is a static closed pose and a00_0001 opens), so the opening
clip is found from the data: the lowest-numbered clip that starts in the skeleton's reference pose
(the closed state the static scene and the collision show) and moves away from it.
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from . import coords

START_ANGLE_DEG = 1.0     # a clip "starts closed" if every track is this close to the reference pose
START_OFFSET_M = 0.01
MIN_ANGLE_DEG = 5.0       # and "opens" if some track moves at least this far by its last frame
MIN_OFFSET_M = 0.05


@dataclass
class ObjectBinders:
    model: str
    flver: bytes
    anibnd: object            # soulstruct Binder (the objbnd's nested anibnd)
    tpfs: list = field(default_factory=list)
    broken_flver: bytes | None = None   # `<model>_1.flver` of a breakable object (rigid pieces as bones)
    broken_hkx: bytes | None = None     # `<model>_1.hkx`: one rigid body per piece


def load_object_binders(obj_dir: Path, model: str) -> ObjectBinders:
    from soulstruct.containers import Binder, TPF
    binder = Binder.from_path(obj_dir / f"{model}.objbnd.dcx")
    flver = next((e for e in binder.entries if e.name.lower().endswith(".flver")), None)
    ani = next((e for e in binder.entries if e.name.lower().endswith(".anibnd")), None)
    if flver is None or ani is None:
        raise ValueError(f"{model}: objbnd has no {'FLVER' if flver is None else 'anibnd'}")
    tpfs = [TPF.from_bytes(e.data) for e in binder.entries if e.name.lower().endswith(".tpf")]
    return ObjectBinders(model, bytes(flver.data), Binder.from_bytes(ani.data), tpfs)


def load_debris_binders(obj_dir: Path, model: str) -> ObjectBinders:
    """Binders of a breakable object's broken variant. Unlike load_object_binders it needs no anibnd (breakable
    objbnds usually have none); `anibnd` is an empty stand-in, and `flver` and `broken_flver` are both the
    `<model>_1` FLVER, `broken_hkx` the `<model>_1` physics. Raises ValueError when `<model>_1.flver` or `<model>_1.hkx` is missing."""
    from types import SimpleNamespace
    from soulstruct.containers import Binder, TPF
    binder = Binder.from_path(obj_dir / f"{model}.objbnd.dcx")
    by_name = {e.name.replace("\\", "/").split("/")[-1].lower(): e for e in binder.entries}
    broken_flver, broken_hkx = by_name.get(f"{model.lower()}_1.flver"), by_name.get(f"{model.lower()}_1.hkx")
    if broken_flver is None or broken_hkx is None:
        raise ValueError(f"{model}: objbnd has no broken variant ({'FLVER' if broken_flver is None else 'HKX'} missing)")
    tpfs = [TPF.from_bytes(e.data) for e in binder.entries if e.name.lower().endswith(".tpf")]
    return ObjectBinders(model, bytes(broken_flver.data), SimpleNamespace(entries=[]), tpfs,
                         bytes(broken_flver.data), bytes(broken_hkx.data))


def load_remo_only_binders(obj_dir: Path, model: str):
    """A source skinned mesh with no standalone anibnd; bones remain FLVER reference-only.

    Its animated armature poses come exclusively from REMO companions, not a fabricated clip.
    """
    from types import SimpleNamespace
    from soulstruct.containers import Binder, TPF
    binder = Binder.from_path(obj_dir / f'{model}.objbnd.dcx')
    flver = next((e for e in binder.entries if e.name.lower().endswith('.flver')), None)
    if flver is None or any(e.name.lower().endswith('.anibnd') for e in binder.entries):
        raise ValueError(f'{model}: unexpected reference-only object binder layout')
    return SimpleNamespace(model=model, flver=bytes(flver.data), anibnd=SimpleNamespace(entries=[]),
                           tpfs=[TPF.from_bytes(e.data) for e in binder.entries if e.name.lower().endswith('.tpf')],
                           remo_reference_only=True)


def _anim_id(entry_name: str) -> int | None:
    stem = entry_name.replace("\\", "/").split("/")[-1].split(".")[0].lower()  # a00_0001
    if not stem.startswith("a") or "_" not in stem:
        return None
    try:
        return int(stem[1:].replace("_", ""))
    except ValueError:
        return None


def _angle_deg(q0, q1) -> float:
    d = abs(q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3])
    return math.degrees(2.0 * math.acos(min(1.0, d)))


def clip_motion(frames: list, track_bones: list, ref: list) -> tuple[float, float, float, float]:
    """(start angle, start offset) of the first frame from the reference pose and (angle, offset) of the
    last frame from the first, maxima over the tracks. frames[f][track] = (t[3], q[4]); ref[bone] = (t, q)."""
    start_a = start_t = move_a = move_t = 0.0
    for tr, bone in enumerate(track_bones):
        if bone < 0 or bone >= len(ref):
            continue
        t0, q0 = frames[0][tr]
        t1, q1 = frames[-1][tr]
        rt, rq = ref[bone]
        start_a = max(start_a, _angle_deg(q0, rq))
        start_t = max(start_t, float(np.linalg.norm(np.subtract(t0, rt))))
        move_a = max(move_a, _angle_deg(q0, q1))
        move_t = max(move_t, float(np.linalg.norm(np.subtract(t1, t0))))
    return start_a, start_t, move_a, move_t


def opens_from_reference(motion: tuple[float, float, float, float]) -> bool:
    start_a, start_t, move_a, move_t = motion
    return start_a <= START_ANGLE_DEG and start_t <= START_OFFSET_M and (move_a >= MIN_ANGLE_DEG or move_t >= MIN_OFFSET_M)


def find_open_clip(anibnd) -> tuple[int | None, dict]:
    """Opening clip id of an object's anibnd (None if no clip qualifies) and per-clip motion figures."""
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX
    skel_e = next((e for e in anibnd.entries if "skeleton" in e.name.lower() and e.name.lower().endswith(".hkx")), None)
    if skel_e is None:
        return None, {"error": "no Skeleton.hkx"}
    skel = skel_e.to_binary_file(SkeletonHKX).skeleton
    poses = skel.get_reference_poses()
    ref = [(list(poses[b.name].translation), [poses[b.name].rotation.x, poses[b.name].rotation.y,
                                              poses[b.name].rotation.z, poses[b.name].rotation.w]) for b in skel.bones]
    clips = sorted((aid, e) for e in anibnd.entries if e.name.lower().endswith(".hkx")
                   and "skeleton" not in e.name.lower() and (aid := _anim_id(e.name)) is not None)
    info, found = {}, None
    for aid, e in clips:
        ac = e.to_binary_file(AnimationHKX).animation_container
        ic = ac.to_interleaved_container() if not ac.is_interleaved else ac
        frames = [[(list(trs.translation), [trs.rotation.x, trs.rotation.y, trs.rotation.z, trs.rotation.w])
                   for trs in frame] for frame in ic.interleaved_data]
        if not frames:
            continue
        m = clip_motion(frames, list(ac.get_track_bone_indices()), ref)
        info[aid] = {"start_deg": round(m[0], 2), "start_m": round(m[1], 3), "move_deg": round(m[2], 1),
                     "move_m": round(m[3], 3), "duration": round(float(ac.hkx_animation.duration), 2)}
        if found is None and opens_from_reference(m):
            found = aid
    return found, info


def yaw_only(part) -> bool:
    """The runtime places characters by position + yaw with unit scale."""
    rx, _, rz = (float(a) for a in part.rotate)
    scale = getattr(part, "scale", (1.0, 1.0, 1.0))
    return abs(rx) < 0.01 and abs(rz) < 0.01 and all(abs(float(s) - 1.0) < 1e-4 for s in scale)


def source_chest_rotation(part) -> list[float] | None:
    """The four tilted Firelink chests use a generated full MSB rotation binding.

    CharTransform already supports quaternions. INST remains compatible position/yaw;
    the runtime restores this source rotation before registering these exact objects.
    Other non-yaw objects and non-unit scale remain unsupported.
    """
    names = {1021650: "o0110_0000", 1021651: "o0110_0001",
             1021652: "o0110_0002", 1021653: "o0110_0003"}
    model = getattr(part, "model", None)
    if (getattr(model, "name", None) != "o0110" or
            names.get(int(getattr(part, "entity_id", -1))) != getattr(part, "name", None)):
        return None
    scale = tuple(float(v) for v in getattr(part, "scale", (1, 1, 1)))
    angles = tuple(float(v) for v in part.rotate)
    if (len(scale) != 3 or not np.isfinite(scale).all() or
            any(abs(v - 1) >= 1e-4 for v in scale) or not np.isfinite(angles).all()):
        return None
    from .character import quat_from_matrix
    linear, _ = coords.msb_matrix((0, 0, 0), angles)
    mirror = np.diag(coords.MIRROR)
    return quat_from_matrix(mirror @ linear @ mirror).tolist()


def instance(part, draw_groups: list[int]) -> tuple:
    """dsf::CharInstance fields for an MSB object (name, runtime position, runtime yaw, draw groups,
    entity id, display mask)."""
    return (part.name, tuple(coords.game_point_to_runtime(part.translate)), coords.game_yaw_to_runtime(part.rotate[1]),
            draw_groups, int(getattr(part, "entity_id", -1)), None)


def object_action(binders: ObjectBinders, objact_rows: dict, open_clip: int) -> tuple[tuple | None, str]:
    """formats.CHAR_OBJ_ACTION fields for an animated object from its ObjActParam row (row id = model
    number: 8540 for o8540) and the dummy point the row names, or (None, why not). Distances in the
    row are centimetres."""
    from soulstruct.flver import FLVER
    from .character import mat4
    row = objact_rows.get(int(binders.model[1:])) if objact_rows else None
    if row is None:
        return None, "no ObjActParam row"
    if int(row["objAnimId"]) != open_clip:
        return None, f"ObjActParam plays clip {row['objAnimId']}, the opening clip is {open_clip}"
    flver = FLVER.from_bytes(binders.flver)
    dummy = next((d for d in flver.dummies if d.reference_id == int(row["objDummyId"])), None)
    if dummy is None:
        return None, f"no dummy {row['objDummyId']} in the FLVER"
    pos = np.array([float(v) for v in dummy.translate])
    fwd = np.array([float(v) for v in dummy.forward])
    pb = dummy.parent_bone_index
    if pb is not None and 0 <= pb < len(flver.bones):  # relative to its parent bone's bind pose
        t, r, s = flver.get_bone_tree().get_bone_armature_space_transforms()[pb]
        m = mat4(list(t), r[:, :], list(s))
        pos, fwd = m[:3, :3] @ pos + m[:3, 3], m[:3, :3] @ fwd
    pos, fwd = pos * coords.MIRROR, fwd * coords.MIRROR
    fwd[1] = 0.0
    if np.linalg.norm(fwd) < 1e-6:
        return None, "dummy forward is vertical"
    fwd /= np.linalg.norm(fwd)
    return (int(row["playerAnimId"]), int(open_clip), float(row["validDist"]) / 100.0, float(row["validPlayerAngle"]),
            float(row["validObjAngle"]), *pos.tolist(), *fwd.tolist(), 0), "ok"


def dummy_frame(binders: ObjectBinders, reference: int) -> tuple[list[float], list[float]]:
    """Original object-local dummy frame, including its FLVER parent transform.

    Event Move/ActionButton dummies are independent of ObjActParam and may have
    attach=-1. That does not discard their valid FLVER parent frame.
    """
    from soulstruct.flver import FLVER
    from .character import mat4
    flver = FLVER.from_bytes(binders.flver)
    matches = [d for d in flver.dummies if d.reference_id == reference]
    if len(matches) != 1:
        raise ValueError(f"{binders.model}: dummy {reference} is not unique")
    dummy = matches[0]
    pos, fwd = np.array(list(dummy.translate)), np.array(list(dummy.forward))
    pb = dummy.parent_bone_index
    if pb is not None and 0 <= pb < len(flver.bones):
        t, r, scale = flver.get_bone_tree().get_bone_armature_space_transforms()[pb]
        m = mat4(list(t), r[:, :], list(scale))
        pos, fwd = m[:3, :3] @ pos + m[:3, 3], m[:3, :3] @ fwd
    pos, fwd = pos * coords.MIRROR, fwd * coords.MIRROR
    fwd[1] = 0
    if not np.isfinite(pos).all() or not np.isfinite(fwd).all() or np.linalg.norm(fwd) < 1e-6:
        raise ValueError("invalid source object dummy frame")
    return pos.tolist(), (fwd / np.linalg.norm(fwd)).tolist()


def plan_doors(msb, obj_dir: Path, decisions: dict[str, str], warn) -> tuple[dict, dict]:
    """Door models (object collision decision "door") that can be animated: model -> (binders, open clip
    id, instance parts). The four source-bound Firelink chests also support pitch/roll;
    other non-yaw transforms and scale stay static. Returns (plan, report)."""
    plan, report = {}, {}
    for model in sorted(m for m, d in decisions.items() if d == "door"):
        parts = [p for p in msb.objects if p.model is not None and p.model.name == model]
        try:
            binders = load_object_binders(obj_dir, model)
            open_id, clips = find_open_clip(binders.anibnd)
        except Exception as ex:  # keep the door static rather than abort the map
            warn(f"door {model}: not animated ({type(ex).__name__}: {ex})")
            report[model] = {"animated": False, "reason": str(ex)}
            continue
        if open_id is None:
            warn(f"door {model}: no clip opens from the reference pose; kept static")
            report[model] = {"animated": False, "reason": "no opening clip", "clips": clips}
            continue
        placed = [p for p in parts if yaw_only(p) or source_chest_rotation(p) is not None]
        static = [p.name for p in parts if not yaw_only(p) and source_chest_rotation(p) is None]
        for name in static:
            warn(f"door {name}: rotated about x/z or scaled; kept static")
        if placed:
            plan[model] = (binders, open_id, placed)
        report[model] = {"animated": bool(placed), "open_clip": open_id, "instances": [p.name for p in placed],
                         "static_instances": static, "clips": clips}
    return plan, report


def plan_animated_props(msb, obj_dir: Path, warn) -> tuple[dict, dict]:
    """Plan the source-driven first-visit Asylum rolling boulder and starting key corpse.

    These MSB instances use the same skeletal object animation format as doors, but they are not
    interactable doors and must not be registered with DoorSystem. Keep the binding narrow and
    source-identified: event 11810211 animates entity 1811215 and swaps to entity 1811216.
    """
    plan, report = {}, {}
    for model, entity_ids in (("o8530", {1811215, 1811216}),):
        parts = [p for p in msb.objects if p.model is not None and p.model.name == model
                 and int(getattr(p, "entity_id", -1)) in entity_ids]
        if {int(p.entity_id) for p in parts} != entity_ids:
            warn(f"animated prop {model}: required source instances {sorted(entity_ids)} are incomplete")
            report[model] = {"animated": False, "reason": "source instances missing"}
            continue
        if any(not yaw_only(p) for p in parts):
            warn(f"animated prop {model}: a source instance has unsupported pitch, roll, or scale")
            report[model] = {"animated": False, "reason": "unsupported instance transform"}
            continue
        try:
            binders = load_object_binders(obj_dir, model)
            clip_id, clips = find_open_clip(binders.anibnd)
        except Exception as ex:
            warn(f"animated prop {model}: not exported ({type(ex).__name__}: {ex})")
            report[model] = {"animated": False, "reason": str(ex)}
            continue
        # EMEVD calls ForceAnimation(o8530, 0), so a heuristic selecting a different first
        # moving clip would break source synchronization.
        if clip_id != 0 or 0 not in clips:
            warn(f"animated prop {model}: source animation 0 is not the verified rolling clip")
            report[model] = {"animated": False, "reason": "animation 0 missing"}
            continue
        plan[model] = (binders, 0, parts)
        report[model] = {"animated": True, "clip": 0, "duration": clips[0]["duration"],
                         "instances": sorted(int(p.entity_id) for p in parts), "clips": clips,
                         "source_event": 11810211}
    # The key treasure has a skinned object mesh. The static world converter deliberately
    # cannot bake it as an unposed FLVER; use its exact MSB default animation instead.
    corpse = [p for p in msb.objects if p.model is not None and p.model.name == "o0500"
              and int(getattr(p, "entity_id", -1)) == 1811600]
    try:
        if len(corpse) != 1 or corpse[0].name != "o0500_0000":
            raise ValueError("source starting-corpse instance 1811600/o0500_0000 missing")
        if not yaw_only(corpse[0]):
            raise ValueError("source starting-corpse transform has unsupported pitch, roll or scale")
        clip = int(corpse[0].default_animation)
        if clip != 10:
            raise ValueError(f"source starting-corpse default animation changed to {clip}; runtime expects 10")
        binders = load_object_binders(obj_dir, "o0500")
        if clip < 0 or not any(e.name.lower().endswith(".hkx") and _anim_id(e.name) == clip
                               for e in binders.anibnd.entries):
            raise ValueError(f"source starting-corpse default animation {clip} missing")
        plan["o0500"] = (binders, clip, corpse)
        report["o0500"] = {"animated": True, "clip": clip, "instances": [1811600],
                           "source_event": 11810350, "source": "MSBObject.default_animation",
                           "visibility_off_flag": 11810000}
    except Exception as ex:
        warn(f"starting corpse o0500: not exported ({type(ex).__name__}: {ex})")
        report["o0500"] = {"animated": False, "reason": str(ex)}
    cinematic = [p for p in msb.objects if p.name == 'o8549_0000']
    if cinematic:
        p = cinematic[0]
        if p.model is None or p.model.name != 'o8549' or p.entity_id != -1 or not yaw_only(p):
            raise ValueError('o8549_0000 source MSB binding changed')
        plan['o8549'] = (load_remo_only_binders(obj_dir, 'o8549'), None, cinematic)
        report['o8549'] = {'animated': True, 'clip': None, 'instances': [-1],
                          'source_event': 180101, 'source': 'REMO-only object root; no standalone animation'}
    return plan, report
