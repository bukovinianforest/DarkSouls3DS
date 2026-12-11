"""Firelink Shrine <-> Undead Parish lift o1460 (m10_02): animated object export and collision split.

Source (local research `lift-research-20261210.md`, knowledge base rows 36, 40, 41): o1460_0000 (entity
1021000) is two counterweighted platforms in two shafts. Platform A is bone `_00`, platform B bone `_10`;
the top gates are bones `_01`/`_02` (shaft A) and `_11`/`_12` (shaft B) and slide in z. Clips 0, 1 and 2
ride (21.67 s), 11 and 12 are the two parked poses, 21 and 22 pop the pressure plates back up.

The converter used to keep o1460 static: `animated_objects.find_open_clip` finds no clip that starts at the
HKX reference pose. This module exports it as an animated object and splits its one collision part into
the two platforms (moved by the runtime in y) and the two gate pairs (switched on and off).

`export` is the recipe step (firelink-lift): the object, the split, the GroupSwitch planes marked zone-only, the
top doorway floor strips in both maps (each map gets the other map's floor up to the hand-off line, as collision
only), both maps' BVHs rebuilt with the moving parts' travel swept, o1460's static draw hidden, and the posed copy
the m10_01 lift room draws (export_burg_copy: clips 11/12, no collision). `header`
writes src/gameplay/progression/firelink_lift_source.h from `extract` (MSB, objbnd, EMEVD, source HKX and the
exported DSA). The lift's sounds reach the m10_02 bank through the sound-additions record
(tools/build_system/ports/sound_banks.json, entry "firelink-lift").

Values that differ from a first reading of the data, pinned here:
- The objbnd names its bones and physics bodies without the model prefix (`_00`, not `o1460_00`).
- The HKX skeleton's reference pose puts the gate bones at x 1.1 / 1.2 (and both B gates at z -1.2385);
  the FLVER bind pose and every clip use x 1.65 / 1.75. The DSA's BONE pose is the FLVER bind pose.
- Physics body `_12` is stored at z -1.2385, 0.75 m from its bone's bind (-1.9885). A gate body follows its
  bone, so a gate part is placed from the bone's pose, not from the body's stored position.
- The FLVER sound dummies 100 (parent `_00`), 101 (`_10`) and 102 (`dummy`) have no attach bone (-1).
"""
from __future__ import annotations

import argparse
import functools
import hashlib
import json
import tempfile
from pathlib import Path

import numpy as np

from .. import animated_objects as objects, character, collision as C, coords, formats as F
from .. import object_collision as OC, sound, textures
from ..gamedir import detect_game, find_map_sources
from ..pipeline import _draw_groups
from ..profiles import PROFILES
from ..validate import validate_bvh_bytes, validate_character_bytes, validate_collision_bytes
from . import burg_taurus_route, event_data as E, parish_gate
from .sources import Sources

MAP = "m10_02_00_00"
BURG = "m10_01_00_00"
PART = "o1460_0000"
MODEL = "o1460"
ENTITY = 1021000
# EMEVD 0/11020300/11020301 clip roles (the header's kClip*/kPose*/kPlates*)
CLIP_IDS = {"first_down": 0, "a_up": 1, "a_down": 2, "pose_s0": 11, "pose_s1": 12, "plates_s0": 21, "plates_s1": 22}
CLIPS = tuple(sorted(CLIP_IDS.values()))
RIDE_CLIPS = (CLIP_IDS["first_down"], CLIP_IDS["a_up"], CLIP_IDS["a_down"])
POSE_CLIPS = (CLIP_IDS["pose_s0"], CLIP_IDS["pose_s1"])
# collision part -> physics bodies (named like their bones); the first body is the platform floor, its bone the
# platform bone
PLATFORM_BODIES = {"o1460_0000_PA": ("_00", "_03", "_04"), "o1460_0000_PB": ("_10", "_13", "_14")}
# collision part -> (gate bodies, the pose clip whose end has that pair closed; the other pose clip has it open)
GATE_BODIES = {"o1460_0000_GA": (("_01", "_02"), POSE_CLIPS[1]), "o1460_0000_GB": (("_11", "_12"), POSE_CLIPS[0])}
SOUND_DUMMIES = (100, 101, 102)   # TAE PlaySound (type 129) points of clips 0, 1 and 2
PART_FLAGS = F.COLL_PART_OBJECT | F.COLL_PART_DOOR
# The posed copy in m10_01 (export_burg_copy): drawn with the lift room floor's display groups (m10_01 group 24,
# the same groups m10_02's lift planes h7016B2/h7017B2 show through their ConnectCollision). FLVER mesh 3 (3088
# vertices, the one material named U+9396 "chain") holds the chains; the copy can leave it out to save memory.
BURG_ROOM = "h1024B1"
BURG_ROOM_GROUPS = [1 << 24, 0, 0, 0]
CHAIN_MESH, CHAIN_MATERIAL = 3, "\u9396"
_KEY = np.dtype([("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
_GAME = np.diag([1.0, 1.0, -1.0])   # runtime <-> game (the mirror is its own inverse)


def source_part(msb):
    part, = [p for p in msb.objects if p.name == PART]
    if int(getattr(part, "entity_id", -1)) != ENTITY or part.model.name != MODEL or not objects.yaw_only(part):
        raise ValueError(f"{PART}: MSB identity or transform changed")
    return part


def _clip_keys(c, clip: int):
    """(ANIM row, (frames, tracks) KEYS rows) of one clip of a parsed DSA."""
    tracks = c.section("INFO", F.CHAR_INFO)[0][2]
    anims = [a for a in c.section("ANIM", F.CHAR_ANIM) if a[0] == clip]
    if len(anims) != 1:
        raise ValueError(f"{MODEL}: clip {clip} missing or repeated")
    anim = anims[0]
    first = anim[6] // F.ANIM_KEY.size
    return anim, np.frombuffer(c.section("KEYS")[0], dtype=_KEY)[first:first + anim[1] * tracks].reshape(anim[1], tracks)


def _model_space(bones, row=None, scale: float = 1.0) -> dict[str, tuple[np.ndarray, np.ndarray]]:
    """Model-space (rotation 3x3, translation) of every bone, game coordinates: the BONE pose, with the tracked
    bones from one KEYS row (translations times the clip's `scale`) when `row` is given. The one forward-kinematics
    path of this module: the poses, the stroke and the gate timing all come from it."""
    model, out = [], {}
    for b in bones:
        if row is not None and b[1] >= 0:
            q, t = row[b[1]]["q"].astype(np.float64), row[b[1]]["t"].astype(np.float64) * scale
        else:
            q, t = np.array(b[17:21], np.float64), np.array(b[14:17], np.float64)
        m = character.mat4(t, character.quat_to_matrix(q / np.linalg.norm(q)))
        if b[0] >= 0:
            m = model[b[0]] @ m
        model.append(m)
        out[b[21].split(b"\0")[0].decode()] = (_GAME @ m[:3, :3] @ _GAME, _GAME @ m[:3, 3])
    return out


def bone_poses(dsa: bytes, clip: int | None = None, frame: int = 0) -> dict[str, tuple[np.ndarray, np.ndarray]]:
    """Model-space (rotation 3x3, translation) of every bone, game coordinates: the BONE pose (clip None) or one
    frame of a clip (-1 = its last frame, the pose EndOfAnimation leaves)."""
    c = F.read_character(dsa)
    bones = c.section("BONE", F.CHAR_BONE)
    if clip is None:
        return _model_space(bones)
    anim, keys = _clip_keys(c, clip)
    return _model_space(bones, keys[frame % anim[1]], anim[5])


@functools.lru_cache(maxsize=16)
def _clip_tracks(dsa: bytes, clip: int) -> tuple:
    """(ANIM row, {bone: (frames, 3) model-space translation, game coordinates}) over every key frame of `clip`:
    bone_poses at each frame. Cached: extract reads each ride clip three times."""
    c = F.read_character(dsa)
    bones = c.section("BONE", F.CHAR_BONE)
    anim, keys = _clip_keys(c, clip)
    frames = [_model_space(bones, row, anim[5]) for row in keys]
    return anim, {name: np.array([f[name][1] for f in frames]) for name in frames[0]}


def _bind_fixed_dummies(dsa: bytes, flver) -> tuple[bytes, list]:
    """DMY1 rows for the sound points that `sound.bind_sound_dummies` leaves out because they have no attach bone.

    Their position is relative to the parent bone's bind pose and they follow no bone, so each becomes a fixed
    model point: the root bone (identity, never animated) at that position. Whether the original moves 100 and
    101 with the platforms is not known (no native evidence)."""
    c = F.read_character(dsa)
    bones = c.section("BONE", F.CHAR_BONE)
    names = [b[21].split(b"\0")[0].decode() for b in bones]
    roots = [i for i, b in enumerate(bones) if b[0] < 0]
    if len(roots) != 1 or names[roots[0]] != MODEL:
        raise ValueError(f"{MODEL}: expected the single root bone {MODEL}")
    root = roots[0]
    rest = bone_poses(dsa)
    if not (np.allclose(rest[MODEL][0], np.eye(3), atol=1e-6) and np.allclose(rest[MODEL][1], 0.0, atol=1e-6)):
        raise ValueError(f"{MODEL}: root bone is not the identity")
    dummies = list(c.section("DMY1", F.CHAR_DUMMY, required=False))
    have = {d[0] for d in dummies}
    arma = flver.get_bone_tree().get_bone_armature_space_transforms()
    added = []
    for ref in SOUND_DUMMIES:
        if ref in have:
            continue
        found = [d for d in flver.dummies if int(d.reference_id) == ref]
        if len(found) != 1 or found[0].attach_bone_index >= 0 or not 0 <= found[0].parent_bone_index < len(arma):
            raise ValueError(f"{MODEL}: sound dummy {ref} is not a single unattached FLVER dummy")
        t, r, s = arma[found[0].parent_bone_index]
        pos = character.mat4(list(t), r[:, :], list(s)) @ np.array([*map(float, found[0].translate), 1.0])
        dummies.append((ref, root, *(pos[:3] * coords.MIRROR)))
        added.append(ref)
    if not added:
        return dsa, added
    writer = F.ContainerWriter(F.CHAR_MAGIC, c.version)
    payload = b"".join(F.CHAR_DUMMY.pack(*d) for d in dummies)
    for tag in c.sections:
        writer.add_section(tag, payload, len(dummies)) if tag == "DMY1" else writer.add_section(tag, *c.section(tag))
    if "DMY1" not in c.sections:
        writer.add_section("DMY1", payload, len(dummies))
    return writer.build(), added


def without_chains(flver_bytes: bytes) -> bytes:
    """The objbnd FLVER without its chain mesh (CHAIN_MESH, material CHAIN_MATERIAL: the only mesh with it)."""
    from soulstruct.flver import FLVER
    flver = FLVER.from_bytes(flver_bytes)
    chains = [i for i, m in enumerate(flver.meshes) if m.material.name.strip() == CHAIN_MATERIAL]
    if chains != [CHAIN_MESH]:
        raise ValueError(f"{MODEL}: chain meshes {chains}, expected [{CHAIN_MESH}]")
    del flver.meshes[CHAIN_MESH]
    return bytes(flver)


def export_object(game: Path, out_map_dir: Path, cache: Path, tex3ds: Path, *, anim_ids=CLIPS,
                  instance=None, drop_chains: bool = False) -> dict:
    """Write <out_map_dir>/objs/o1460/o1460.dsa and its textures. `instance` (formats.CHAR_INSTANCE fields as
    animated_objects.instance returns them) defaults to the m10_02 MSB instance of o1460_0000. `drop_chains`
    leaves out the chain mesh (without_chains)."""
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.flver import FLVER
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX
    game, out_map_dir = Path(game), Path(out_map_dir)
    if instance is None:
        part = source_part(MSB.from_path(game / "map/MapStudio" / (MAP + ".msb")))
        instance = objects.instance(part, _draw_groups(part))
    library = textures.TextureLibrary()
    sources = find_map_sources(detect_game(game), MAP)
    for path in sources.tpf_binders:
        library.add_binder(path)
    for path in sources.loose_tpfs:
        library.add_loose_tpf(path)
    binder = objects.load_object_binders(game / "obj", MODEL)
    # Every clip must animate every bone: an untracked bone would fall back to the HKX reference pose.
    skeleton, = [e for e in binder.anibnd.entries if e.name.lower().endswith("skeleton.hkx")]
    bone_count = len(skeleton.to_binary_file(SkeletonHKX).skeleton.bones)
    clips = {character._anim_id(e.name): e for e in binder.anibnd.entries
             if e.name.lower().endswith(".hkx") and e is not skeleton}
    for aid in anim_ids:
        if aid not in clips:
            raise ValueError(f"{MODEL}: no clip {aid}")
        tracked = clips[aid].to_binary_file(AnimationHKX).animation_container.get_track_bone_indices()
        if sorted(tracked) != list(range(bone_count)):
            raise ValueError(f"{MODEL}: clip {aid} does not animate every bone")
    binder.flver_reference_pose = True
    if drop_chains:
        binder.flver = without_chains(binder.flver)

    def texture(stem):
        source = library.get(stem)
        return source.loader() if source else None

    dest = out_map_dir / "objs" / MODEL
    converter = textures.Tex3dsConverter(Path(tex3ds), Path(cache), 4)
    result = character.convert_character(None, MODEL, [instance], dest, converter, PROFILES["low"], tuple(anim_ids),
                                         binders=binder, texture_source=texture, texel_scale=1.0, obj_action=None)
    path = dest / (MODEL + ".dsa")
    data, fixed = _bind_fixed_dummies(path.read_bytes(), FLVER.from_bytes(binder.flver))
    stats = result.stats
    character_data = F.read_character(data)
    unbound = sorted(sound.tae_sound_dummy_refs(character_data)
                     - {d[0] for d in character_data.section("DMY1", F.CHAR_DUMMY, required=False)})
    if unbound:   # a PlaySound without its point would go silent at runtime
        raise ValueError(f"{MODEL}: TAE sound events reference dummies that cannot be bound: {unbound} "
                         f"({stats['sound_dummies']['unavailable']})")
    path.write_bytes(data)
    validation = validate_character_bytes(data, dest)
    if validation["errors"] or stats["skipped_meshes"] or stats["missing_animations"] or stats["tae_error"]:
        raise ValueError(f"{MODEL}: {validation['errors']} {stats['skipped_meshes']} {stats['missing_animations']} "
                         f"{stats['tae_error']}")
    return {"dsa": str(path.relative_to(out_map_dir)), "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "animations": stats["animations"], "bones": stats["bones"], "triangles": stats["triangles"],
            "textures": stats["textures"], "tae_event_types": stats["tae_event_types"],
            "sound_dummies": {"bound": stats["sound_dummies"]["added"], "fixed_on_root": fixed},
            "skipped_meshes": stats["skipped_meshes"], "validation_errors": validation["errors"]}


def export_burg_copy(game: Path, burg_map_dir: Path, out_map_dir: Path, cache: Path, tex3ds: Path,
                     drop_chains: bool = False) -> dict:
    """Write <out_map_dir>/objs/o1460 for m10_01 (<burg_map_dir> is its bundle folder; read only): the lift as m10_01
    draws it from the lift room, where the original shows m10_02's o1460 through both maps being loaded. Clips 11
    and 12 only (the runtime poses it from the flags as EMEVD 0 does), the m10_02 MSB placement, the display groups
    of the lift room floor h1024B1 as draw groups, and no collision part (m10_02 owns the lift's collision)."""
    from soulstruct.darksouls1r.maps import MSB
    rows = F.read_collision((Path(burg_map_dir) / "collision.dsc").read_bytes()).section("CPRT", F.COLL_PART)
    names = [r[0].split(b"\0")[0].decode() for r in rows]
    groups = list(rows[_part_index(names, BURG_ROOM)][1:5])
    if groups != BURG_ROOM_GROUPS:
        raise ValueError(f"{BURG}/{BURG_ROOM}: display groups {groups}, expected group 24")
    if any(n.startswith(MODEL) for n in names):
        raise ValueError(f"{BURG}: collision already has an {MODEL} part")
    part = source_part(MSB.from_path(Path(game) / "map/MapStudio" / (MAP + ".msb")))
    report = export_object(game, out_map_dir, cache, tex3ds, anim_ids=POSE_CLIPS,
                           instance=objects.instance(part, groups), drop_chains=drop_chains)
    return {**report, "draw_groups": groups, "chains_dropped": drop_chains}


def _body_mesh(body, linear, translate, shift):
    """One rigid body as triangles in runtime coordinates, moved by `shift` (game model space) first: the same
    transform path as object_collision.object_collision_from_physics."""
    rot, pos = OC._hk_transform(body.motion.motionState.transform)
    pieces = []
    for v, f, convex in OC.shape_triangles(body.collidable.shape):
        world = coords.to_runtime_points(v @ rot.T + pos + shift, linear, translate)
        pieces.append((world, OC._orient_outwards(world, f) if convex else f))
    return pieces


def lift_parts(physics, msb_part, dsa: bytes) -> list:
    """The four collision parts (object_collision.ObjectCollision), in the order PA, PB, GA, GB.

    Platforms: their bodies in the bind pose (the runtime moves them by the platform bone's y). Gates: each body
    where its bone stands at the end of the clip that closes the pair."""
    bodies = {}
    for system in physics.systems:
        for body in system.rigidBodies:
            if str(body.name) in bodies:
                raise ValueError(f"{MODEL}: physics body {body.name} repeated")
            bodies[str(body.name)] = body
    wanted = [b for group in PLATFORM_BODIES.values() for b in group]
    wanted += [b for group, _clip in GATE_BODIES.values() for b in group]
    if sorted(bodies) != sorted(wanted):
        raise ValueError(f"{MODEL}: physics bodies changed: {sorted(bodies)}")
    linear, translate = coords.msb_matrix(msb_part.translate, msb_part.rotate, getattr(msb_part, "scale", (1, 1, 1)))
    rest = bone_poses(dsa)
    plan = []
    for name, members in PLATFORM_BODIES.items():
        shifts = []
        for b in members:
            pos = OC._hk_transform(bodies[b].motion.motionState.transform)[1]
            if not np.allclose(pos, rest[b][1], atol=1e-3):
                raise ValueError(f"{MODEL}: platform body {b} is not at its bone's bind pose")
            shifts.append(np.zeros(3))
        plan.append((name, members, shifts))
    for name, (members, clip) in GATE_BODIES.items():
        closed = bone_poses(dsa, clip, -1)
        shifts = []
        for b in members:
            rot, pos = OC._hk_transform(bodies[b].motion.motionState.transform)
            if not (np.allclose(rot, np.eye(3), atol=1e-6) and np.allclose(closed[b][0], np.eye(3), atol=1e-3)):
                raise ValueError(f"{MODEL}: gate {b} rotates; only a sliding gate is supported")
            shifts.append(closed[b][1] - pos)
        plan.append((name, members, shifts))
    parts = []
    for name, members, shifts in plan:
        vs, fs, base = [], [], 0
        for b, shift in zip(members, shifts):
            for v, f in _body_mesh(bodies[b], linear, translate, shift):
                vs.append(v.astype(np.float32))
                fs.append(f + base)
                base += len(v)
        parts.append(OC.ObjectCollision(name, MODEL, PART_FLAGS, np.concatenate(vs),
                                        np.concatenate(fs).astype(np.uint32)))
    return parts


def split_collision(collision: bytes, physics, msb_part, dsa: bytes) -> bytes:
    """Replace part o1460_0000 by the four lift parts (PA, PB, GA, GB, appended after the other parts, each with
    its own vertices). Every other part keeps its record, triangles and relative order; the grid is rebuilt.
    The BVH is not: rebuild collision.bvh for the result."""
    data, env, container = burg_taurus_route._read(collision)
    names = [p.name for p in data.parts]
    if names.count(PART) != 1 or set(names) & {*PLATFORM_BODIES, *GATE_BODIES}:
        raise ValueError(f"{PART}: expected one unsplit lift part")
    index = names.index(PART)
    if data.parts[index].flags != PART_FLAGS:
        raise ValueError(f"{PART}: not a door object part")
    removed = data.tri_part == index
    gone = np.unique(data.triangles[removed])
    if np.intersect1d(gone, data.triangles[~removed]).size:
        raise ValueError(f"{PART}: shares vertices with another part")
    keep = np.ones(len(data.vertices), bool)
    keep[gone] = False
    remap = np.cumsum(keep) - 1
    data.vertices = data.vertices[keep]
    data.triangles = remap[data.triangles[~removed]].astype(np.uint32)
    part = data.tri_part[~removed]
    data.tri_part = np.where(part > index, part - 1, part).astype(np.uint16)
    data.tri_material, data.tri_flags = data.tri_material[~removed], data.tri_flags[~removed]
    del data.parts[index]
    C.add_object_parts(data, lift_parts(physics, msb_part, dsa))
    return _collision_bytes(data, env, container, MAP, "split collision")


def hide_static(scene: bytes) -> bytes:
    """Zero the static draws of o1460_0000 in a scene.dsm (it is drawn as the animated object instead)."""
    return parish_gate.replace_static_draws(scene, {PART: ENTITY})


# ---------------------------------------------------------------------------- travel, doorway strips, header, step
# platform A (model z +1.2385), platform B (-1.2385): the bones of the platform floor bodies
PLATFORM_BONES = tuple(bodies[0] for bodies in PLATFORM_BODIES.values())
# gate pair (0 = A, 1 = B) -> (gate bones, the pose clip whose end has the pair closed, the one with it open)
GATE_PAIRS = tuple((gates, closed, *(c for c in POSE_CLIPS if c != closed)) for gates, closed in GATE_BODIES.values())
STROKE_CLIPS = RIDE_CLIPS + POSE_CLIPS             # plates_s0/s1 move only the plates
FLAG_ACTIVATED, FLAG_A_BOTTOM = 11020300, 11020302
REGIONS = (1022000, 1022001, 1022002, 1022003)
# Top doorway, runtime coordinates (KB #42). Each map gets the other map's floor there as a collision-only map
# part: (source part, strip part, x range, whole triangles inside the range (True) or touching it (False)).
FIRELINK_STRIP = ("h0017B2_0000", "h0017B2_0000_L", (-5.72, -3.22), True)   # m10_02 floor up to the gates
BURG_STRIP = ("h1024B1", "h1024B1_0000_L", (-3.34, -1.28), False)          # m10_01 room floor at the line
STRIP_Z, STRIP_Y = (-110.0, -106.1), (28.2, 28.7)
# Hand-off line: the middle of the overlap of the m10_02 strips (end x -3.22) and the m10_01 floor (start x -3.34);
# the margin keeps either side's trigger on its own floor. Height band: crossesBurgSeam's 0.75 m.
SEAM_X, SEAM_MARGIN, SEAM_Y, SEAM_Y_BAND = -3.28, 0.05, 28.46, 0.75
_EPS = 1e-3


def _platform_offsets(dsa: bytes, rest_y: float, clip: int) -> list[np.ndarray]:
    tracks = _clip_tracks(dsa, clip)[1]
    return [tracks[bone][:, 1] - rest_y for bone in PLATFORM_BONES]


def _bind_y(dsa: bytes) -> float:
    rest = bone_poses(dsa)
    ys = [float(rest[b][1][1]) for b in PLATFORM_BONES]
    if abs(ys[0] - ys[1]) > 1e-4:
        raise ValueError(f"{MODEL}: platforms A and B have different bind heights {ys}")
    return ys[0]


def stroke(dsa: bytes) -> tuple[float, float]:
    """(lowest, highest) y offset of the platform bones from their bind pose over every key frame of clips 0, 1,
    2, 11 and 12: the travel the platform parts PA and PB (stored in the bind pose) take."""
    rest_y = _bind_y(dsa)
    offsets = np.concatenate([o for clip in STROKE_CLIPS for o in _platform_offsets(dsa, rest_y, clip)])
    return float(offsets.min()), float(offsets.max())


def _check_clips(dsa: bytes, rest_y: float, low: float) -> None:
    """Fail closed unless the clips move the platforms as the events assume: (A start, A end, B start, B end)."""
    want = {"first_down": "TBTT", "a_up": "BTTB", "a_down": "TBBT", "pose_s0": "TTBB", "pose_s1": "BBTT",
            "plates_s0": "TTBB", "plates_s1": "BBTT"}
    for role, levels in want.items():
        clip = CLIP_IDS[role]
        a, b = _platform_offsets(dsa, rest_y, clip)
        got = "".join("T" if v > -0.5 else "B" if v < low + 0.5 else "?" for v in (a[0], a[-1], b[0], b[-1]))
        if got != levels:
            raise ValueError(f"{MODEL}: clip {clip} moves the platforms {got}, expected {levels}")


def _gate_schedule(dsa: bytes) -> dict:
    """Per ride clip, the gate pair that closes at its start and the one that opens at its end, from the gate
    bones' z keys. A gate passes half travel when its z crosses the middle of its open and closed z (the end
    poses of clips 11 and 12); the pair counts as closed while every gate of it is at least half closed."""
    poses = {}
    for pair, (gates, closed_clip, open_clip) in enumerate(GATE_PAIRS):
        for gate in gates:
            poses[gate] = (_clip_tracks(dsa, closed_clip)[1][gate][-1, 2], _clip_tracks(dsa, open_clip)[1][gate][-1, 2])
    closing, opening, close_times, open_times = [], [], [], []
    for clip in RIDE_CLIPS:
        moves = {}
        for pair, (gates, _closed, _open) in enumerate(GATE_PAIRS):
            for gate in gates:
                anim, tracks = _clip_tracks(dsa, clip)
                z, (closed, opened) = tracks[gate][:, 2], poses[gate]
                tol = 2.0 * anim[5]
                state = lambda v: "closed" if abs(v - closed) <= tol else "open" if abs(v - opened) <= tol else "?"
                side = np.sign(z - 0.5 * (closed + opened))
                cross = np.nonzero(side[1:] != side[:-1])[0]
                if len(cross) != 1:
                    raise ValueError(f"{MODEL}: gate {gate} crosses half travel {len(cross)} times in clip {clip}")
                k = int(cross[0])
                when = (k + (0.5 * (closed + opened) - z[k]) / (z[k + 1] - z[k])) / anim[3]
                moves.setdefault(pair, []).append((state(z[0]), state(z[-1]), float(when)))
        kinds = {pair: {(a, b) for a, b, _t in m} for pair, m in moves.items()}
        shut = [p for p, k in kinds.items() if k == {("open", "closed")}]
        free = [p for p, k in kinds.items() if k == {("closed", "open")}]
        if len(shut) != 1 or len(free) != 1:
            raise ValueError(f"{MODEL}: clip {clip} does not close one gate pair and open the other: {kinds}")
        closing.append(shut[0])
        opening.append(free[0])
        close_times += [t for _a, _b, t in moves[shut[0]]]
        open_times += [t for _a, _b, t in moves[free[0]]]
    for times in (close_times, open_times):
        if max(times) - min(times) > 1.0 / 30.0:
            raise ValueError(f"{MODEL}: gate half-travel times spread over more than a frame: {times}")
    return {"closing_pair": closing, "opening_pair": opening, "gate_close_mid": max(close_times),
            "gate_open_mid": min(open_times)}


def _require(calls, name, **args):
    found = E.find(calls, name, **args)
    if len(found) != 1:
        raise ValueError(f"{MAP} EMEVD changed: {len(found)} x {name} {args}")
    return found[0]


def _check_events(script) -> None:
    """EMEVD 0 (pose from the flags), 11020300 (first ride) and 11020301 (ride loop), as the design reads them."""
    pose = {clip: _require(script.event(0).calls, "EndOfAnimation", obj=ENTITY, animation_id=clip) for clip in (11, 12)}
    if not (f"FlagEnabled({FLAG_ACTIVATED})" in pose[11].guards and f"FlagDisabled({FLAG_A_BOTTOM})" in pose[11].guards
            and f"FlagEnabled({FLAG_ACTIVATED})" in pose[12].guards
            and f"not (FlagDisabled({FLAG_A_BOTTOM}))" in pose[12].guards):
        raise ValueError(f"{MAP} EMEVD 0: lift pose guards changed")
    first = script.event(FLAG_ACTIVATED).calls
    _require(first, "CharacterInsideRegion", character="PLAYER", region=1022003)
    line = lambda calls, name, **a: _require(calls, name, **a).line
    if not (line(first, "EnableFlag", flag=FLAG_ACTIVATED) < line(first, "ForceAnimation", entity=ENTITY, animation_id=0)
            and line(first, "EnableFlag", flag=FLAG_A_BOTTOM) < line(first, "ForceAnimation", entity=ENTITY, animation_id=0)
            < line(first, "CharacterOutsideRegion", character="PLAYER", region=1022001)
            < line(first, "ForceAnimation", entity=ENTITY, animation_id=22)):
        raise ValueError(f"{MAP} EMEVD {FLAG_ACTIVATED}: first ride changed")
    _require(first, "CharacterOutsideRegion", character="PLAYER", region=1022002)
    loop = script.event(FLAG_ACTIVATED + 1).calls
    tests, pairs = {"FlagEnabled": "on", "FlagDisabled": "off"}, set()
    last = None
    for call in loop:
        if call.in_condition and call.name in tests and call.args.get("flag") == FLAG_A_BOTTOM:
            last = tests[call.name]
        elif call.in_condition and call.name == "CharacterInsideRegion" and call.args.get("character") == "PLAYER":
            pairs.add((last, call.args["region"]))
    if pairs != {("off", 1022000), ("on", 1022001), ("on", 1022002), ("off", 1022003)}:
        raise ValueError(f"{MAP} EMEVD {FLAG_ACTIVATED + 1}: ride triggers changed: {sorted(pairs, key=str)}")
    for flag_call, ride, plates, leave in (("EnableFlag", 2, 22, (1022001, 1022002)),
                                           ("DisableFlag", 1, 21, (1022000, 1022003))):
        order = [line(loop, flag_call, flag=FLAG_A_BOTTOM), line(loop, "ForceAnimation", entity=ENTITY, animation_id=ride),
                 *(line(loop, "CharacterOutsideRegion", character="PLAYER", region=r) for r in leave),
                 line(loop, "ForceAnimation", entity=ENTITY, animation_id=plates)]
        if order != sorted(order):
            raise ValueError(f"{MAP} EMEVD {FLAG_ACTIVATED + 1}: {flag_call} -> clip {ride} -> {plates} order changed")


def _part_index(names, name) -> int:
    if names.count(name) != 1:
        raise ValueError(f"collision part {name}: {names.count(name)} found")
    return names.index(name)


def _strip_triangles(vertices, triangles, tri_part, tri_flags, part: int, x, inside: bool) -> np.ndarray:
    """Indices of the walkable triangles of `part` inside (or touching) the doorway box x * STRIP_Y * STRIP_Z."""
    sel = np.nonzero((tri_part == part) & (tri_flags & 1).astype(bool))[0]
    tri = vertices[triangles[sel]].astype(np.float64)
    lo, hi = tri.min(1), tri.max(1)
    box_lo, box_hi = np.array([x[0], STRIP_Y[0], STRIP_Z[0]]), np.array([x[1], STRIP_Y[1], STRIP_Z[1]])
    if inside:
        keep = ((lo >= box_lo - _EPS) & (hi <= box_hi + _EPS)).all(1)
    else:
        keep = ((hi >= box_lo - _EPS) & (lo <= box_hi + _EPS)).all(1)
    return sel[keep]


def _collision_bytes(data, env, container, map_id: str, what: str) -> bytes:
    """`data` (read from `container` by burg_taurus_route._read and edited) written as collision.dsc bytes in the
    container's version, validated, with the navigation bytes unchanged."""
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "collision.dsc"
        C.write_collision(data, env, path, version=container.version)
        result = path.read_bytes()
    errors = validate_collision_bytes(result)["errors"]
    if errors:
        raise ValueError(f"{map_id}: {what} invalid: {errors}")
    after = F.read_collision(result)
    if any(after.section(tag) != container.section(tag) for tag in ("NVTX", "NTRI")):
        raise ValueError(f"{map_id}: navigation bytes changed")
    return result


def doorway_strips(burg_collision: bytes, firelink_collision: bytes) -> tuple[bytes, bytes]:
    """(m10_01 collision + h0017B2_0000_L, m10_02 collision + h1024B1_0000_L).

    Each strip is a copy of the other map's walkable floor triangles at the top doorway (whole triangles, their
    material and flags), appended as a map part with flags 0, no display or navmesh groups (the visual zone keeps
    the last floor's groups over it) and its own vertices. Every existing part, triangle and the navigation stay
    as they are; the grid is rebuilt. In the original both maps are loaded at once, so this is the floor the
    player stands on until the map hand-off at the seam line."""
    pieces = []
    for blob, (part, strip, x, inside) in ((firelink_collision, FIRELINK_STRIP), (burg_collision, BURG_STRIP)):
        data, _env, _container = burg_taurus_route._read(blob)
        sel = _strip_triangles(data.vertices, data.triangles, data.tri_part, data.tri_flags,
                               _part_index([p.name for p in data.parts], part), x, inside)
        if len(sel) < 2:
            raise ValueError(f"{part}: {len(sel)} doorway floor triangles")
        used, faces = np.unique(data.triangles[sel], return_inverse=True)
        pieces.append((strip, data.vertices[used].astype(np.float32), faces.reshape(-1, 3).astype(np.uint32),
                       data.tri_material[sel].copy(), data.tri_flags[sel].copy()))
    out = []
    for map_id, blob, (name, vertices, faces, material, flags) in ((BURG, burg_collision, pieces[0]),
                                                                   (MAP, firelink_collision, pieces[1])):
        data, env, container = burg_taurus_route._read(blob)
        if name in [p.name for p in data.parts] or len(data.parts) >= 0xFFFF:
            raise ValueError(f"{name}: strip already present or no free part index")
        index = len(data.parts)
        data.triangles = np.concatenate([data.triangles, faces + len(data.vertices)]).astype(np.uint32)
        data.vertices = np.concatenate([data.vertices, vertices])
        data.tri_part = np.concatenate([data.tri_part, np.full(len(faces), index, np.uint16)])
        data.tri_material = np.concatenate([data.tri_material, material]).astype(np.uint8)
        data.tri_flags = np.concatenate([data.tri_flags, flags]).astype(np.uint8)
        data.parts.append(C.CollisionPart(name, [0] * 4, [0] * 4, None, vertices.min(0), vertices.max(0), 0))
        out.append(_collision_bytes(data, env, container, map_id, f"{name} strip collision"))
    return out[0], out[1]


def _footprint(physics) -> tuple[float, float]:
    """Half extents (x, z) of the platform floor bodies _00/_10 around their bone; their top is the bone height."""
    bodies = {str(b.name): b for system in physics.systems for b in system.rigidBodies}
    halves = []
    for bone in PLATFORM_BONES:
        rot, pos = OC._hk_transform(bodies[bone].motion.motionState.transform)
        pts = np.concatenate([v @ rot.T + pos for v, _f, _convex in OC.shape_triangles(bodies[bone].collidable.shape)])
        lo, hi = pts.min(0), pts.max(0)
        if not (np.allclose(0.5 * (lo + hi)[[0, 2]], pos[[0, 2]], atol=1e-3) and abs(hi[1] - pos[1]) <= 1e-3):
            raise ValueError(f"{MODEL}: platform body {bone} is not centred under its bone")
        halves.append(0.5 * (hi - lo)[[0, 2]])
    if not np.allclose(halves[0], halves[1], atol=1e-4):
        raise ValueError(f"{MODEL}: platforms A and B differ in size")
    return float(halves[0][0]), float(halves[0][1])


def _seam(src: Sources) -> dict:
    """Verify the hand-off line against the source HKX floors that doorway_strips copies (same selection)."""
    from soulstruct.darksouls1r.maps import MSB
    floors = {}
    for map_id, (part, _strip, x, inside) in ((MAP, FIRELINK_STRIP), (BURG, BURG_STRIP)):
        msb = MSB.from_path(src.path(f"map/MapStudio/{map_id}.msb"))
        bhd = find_map_sources(detect_game(src.root), map_id).hkx_hi
        for half in (bhd, bhd.with_suffix(".hkxbdt")):          # recorded (SHA-256) through Sources
            src.path(half.relative_to(src.root).as_posix())
        data = C.load_collision(msb, bhd, part_names=frozenset({part}))
        sel = _strip_triangles(data.vertices, data.triangles, data.tri_part, data.tri_flags,
                               _part_index([p.name for p in data.parts], part), x, inside)
        floors[map_id] = data.vertices[data.triangles[sel]].astype(np.float64)
    fl, burg = floors[MAP], floors[BURG]
    end, start = float(fl[..., 0].max()), float(burg[..., 0].min())
    z0, z1 = float(fl[..., 2].min()), float(fl[..., 2].max())
    if not (start < SEAM_X - SEAM_MARGIN and SEAM_X + SEAM_MARGIN < end and abs(SEAM_X - 0.5 * (start + end)) <= 0.005
            and all(abs(f[..., 1] - SEAM_Y).max() <= 0.01 for f in (fl, burg))
            and STRIP_Z[0] <= z0 <= STRIP_Z[0] + 0.05 and STRIP_Z[1] - 0.05 <= z1 <= STRIP_Z[1]):
        raise ValueError(f"doorway floors changed: m10_02 ends at x {end}, m10_01 starts at {start}, z {z0}..{z1}")
    return {"firelink_floor_end_x": end, "burg_floor_start_x": start, "doorway_z": (z0, z1)}


def extract(game: Path, dsa: bytes) -> dict:
    """Every value of the generated header, from the MSB, the objbnd physics, the EMEVD, the source HKX floors and
    the exported o1460 DSA; fails closed when a source no longer says what the lift design reads from it."""
    from soulstruct.darksouls1r.maps import MSB
    from ..breakable_collision import intact_physics
    src = Sources.open(Path(game))
    msb = MSB.from_path(src.path(f"map/MapStudio/{MAP}.msb"))
    part = source_part(msb)
    physics = intact_physics(src.path(f"obj/{MODEL}.objbnd.dcx").parent, MODEL, {})
    _check_events(E.load_script(src, f"event/{MAP}.emevd.dcx", MAP))
    regions = []
    for r in sorted((r for r in msb.regions if r.entity_id in REGIONS), key=lambda r: r.entity_id):
        if type(r.shape).__name__ != "BoxShape" or any(float(v) for v in r.rotate):
            raise ValueError(f"region {r.entity_id}: not an unrotated box")
        x, y, z = (float(v) for v in r.translate)
        regions.append((r.entity_id, x, y, -z, r.shape.width / 2, r.shape.depth / 2, float(r.shape.height)))
    if [r[0] for r in regions] != list(REGIONS):
        raise ValueError(f"lift regions missing: {[r[0] for r in regions]}")
    c, rest_y = F.read_character(dsa), _bind_y(dsa)
    low, high = stroke(dsa)
    _check_clips(dsa, rest_y, low)
    durations = {float(a[4]) for a in c.section("ANIM", F.CHAR_ANIM) if a[0] in RIDE_CLIPS}
    if len(durations) != 1:
        raise ValueError(f"{MODEL}: ride clips differ in length {durations}")
    bound = {d[0] for d in c.section("DMY1", F.CHAR_DUMMY)}
    refs = sound.tae_sound_dummy_refs(c)
    if refs != set(SOUND_DUMMIES) or not set(SOUND_DUMMIES) <= bound:
        raise ValueError(f"{MODEL}: sound dummies changed: {sorted(refs)}")
    linear, translate = coords.msb_matrix(part.translate, part.rotate, getattr(part, "scale", (1, 1, 1)))
    rest = bone_poses(dsa)
    platforms = [coords.to_runtime_points(np.array([rest[b][1]]), linear, translate)[0] for b in PLATFORM_BONES]
    if abs(platforms[0][0] - platforms[1][0]) > 1e-4:
        raise ValueError(f"{MODEL}: platforms A and B are not side by side in z")
    seam = _seam(src)                            # reads the source HKX floors: before the source list is taken
    return {"sources": dict(sorted(src.used.items())), "entity": ENTITY, "flag_activated": FLAG_ACTIVATED,
            "flag_a_bottom": FLAG_A_BOTTOM, "clips": dict(CLIP_IDS), "ride_duration": durations.pop(),
            "regions": regions, "object_name": PART, "platform_parts": list(PLATFORM_BODIES),
            "gate_parts": list(GATE_BODIES), "platform_bones": list(PLATFORM_BONES), "bind_y": rest_y,
            "stroke": (low, high), "footprint": _footprint(physics), "platform_x": float(platforms[0][0]),
            "platform_z": tuple(float(p[2]) for p in platforms), **_gate_schedule(dsa), "seam_x": SEAM_X,
            "seam_margin": SEAM_MARGIN, "seam_z": STRIP_Z, "seam_y": SEAM_Y, "seam_y_band": SEAM_Y_BAND,
            "seam_source": seam, "sound_dummies": sorted(SOUND_DUMMIES)}


def header(d: dict) -> str:
    f = lambda x: f"{float(x):.9f}f"
    names = lambda xs: "{" + ", ".join(f'"{x}"' for x in xs) + "}"
    u8 = lambda xs: "{" + ", ".join(f"{int(x)}u" for x in xs) + "}"
    rows = []
    for rid, x, y, z, hx, hz, h in d["regions"]:
        shaft = "A" if abs(z - d["platform_z"][0]) < abs(z - d["platform_z"][1]) else "B"
        rows.append(f"    {{{rid}u, {f(x)}, {f(y)}, {f(z)}, {f(hx)}, {f(hz)}, {f(h)}}},  "
                    f"// {'top' if y > 0 else 'bottom'} landing, shaft {shaft}")
    clips = d["clips"]
    return "\n".join([
        "// Generated by dsconv.gameplay.firelink_lift (python -m dsconv.gameplay.firelink_lift --header); do not",
        "// hand edit. Firelink Shrine <-> Undead Parish lift o1460 (m10_02). Runtime coordinates (x, y, -z).",
        "// Sources (SHA-256):",
        *(f"//   {rel} {digest}" for rel, digest in d["sources"].items()),
        "#pragma once",
        "#include <cstdint>",
        "namespace ds::gameplay::firelink_lift_source {",
        "// MSB m10_02 part o1460_0000 entity_id; EMEVD 0/11020300/11020301 animate entity 1021000.",
        f"constexpr uint32_t kEntity = {d['entity']}u;",
        "// EMEVD 11020300: its own event flag, set by the first ride (EnableFlag before ForceAnimation 0).",
        f"constexpr uint32_t kFlagActivated = {d['flag_activated']}u;",
        "// EMEVD 11020300/11020301: set before clip 0 or 2, cleared before clip 1. EMEVD 0: off -> pose 11, on -> pose",
        "// 12, whose end has platform A at the bottom and B at the top (DSA KEYS of clip 12).",
        f"constexpr uint32_t kFlagABottom = {d['flag_a_bottom']}u;",
        "// Clip ids: EMEVD 11020300/11020301 ForceAnimation, EMEVD 0 EndOfAnimation; motion from objbnd anibnd.",
        f"constexpr uint32_t kClipFirstDown = {clips['first_down']}u;  // 11020300: A top -> bottom, B stays at the top",
        f"constexpr uint32_t kClipAUp = {clips['a_up']}u;        // 11020301, flag on: A bottom -> top, B top -> bottom",
        f"constexpr uint32_t kClipADown = {clips['a_down']}u;      // 11020301, flag off: A top -> bottom, B bottom -> top",
        f"constexpr uint32_t kPoseS0 = {clips['pose_s0']}u;        // EMEVD 0, flag off: A top, B bottom",
        f"constexpr uint32_t kPoseS1 = {clips['pose_s1']}u;        // EMEVD 0, flag on: A bottom, B top",
        f"constexpr uint32_t kPlatesS0 = {clips['plates_s0']}u;      // after clip 1: pressure plates only",
        f"constexpr uint32_t kPlatesS1 = {clips['plates_s1']}u;      // after clips 0 and 2: pressure plates only",
        "// Length of clips 0, 1 and 2 (objbnd anibnd a00_0000..0002 as exported: DSA ANIM duration), seconds.",
        f"constexpr float kRideDuration = {f(d['ride_duration'])};",
        "struct Region { uint32_t id; float x, y, z, half_x, half_z, height; };",
        "// MSB m10_02 box regions (unrotated): translate (y = the box base), width / 2, depth / 2, height.",
        "constexpr Region kRegions[4] = {",
        *rows,
        "};",
        "// MSB part, and the collision parts dsconv.gameplay.firelink_lift splits it into.",
        f'constexpr const char* kObjectName = "{d["object_name"]}";',
        f"constexpr const char* kPlatformPart[2] = {names(d['platform_parts'])};",
        f"constexpr const char* kGatePart[2] = {names(d['gate_parts'])};",
        "// objbnd FLVER bones of platforms A and B (DSA BONE names).",
        f"constexpr const char* kPlatformBone[2] = {names(d['platform_bones'])};",
        "// Model-space y of _00 and _10 in the FLVER bind pose (DSA BONE): the platform parts are stored there.",
        f"constexpr float kBindY = {f(d['bind_y'])};",
        "// Lowest and highest platform bone y minus kBindY over every key frame of clips 0, 1, 2, 11, 12 (DSA KEYS).",
        f"constexpr float kLowestOffset = {f(d['stroke'][0])}, kHighestOffset = {f(d['stroke'][1])};",
        "// objbnd o1460.hkx bodies _00/_10 (platform floor boxes): half extents around the bone; top = bone y.",
        f"constexpr float kFootprintHalfX = {f(d['footprint'][0])}, kFootprintHalfZ = {f(d['footprint'][1])};",
        "// MSB o1460_0000 placement applied to the bind position of bones _00 (A) and _10 (B).",
        f"constexpr float kPlatformX = {f(d['platform_x'])};",
        f"constexpr float kPlatformZ[2] = {{{f(d['platform_z'][0])}, {f(d['platform_z'][1])}}};",
        "// Gate bone z keys of clips 0, 1, 2: a gate is half closed when its z passes the middle of its open and",
        "// closed z (clip 11/12 end poses). Close: the latest time every gate of the closing pair is half closed;",
        "// open: the earliest time a gate of the opening pair is half open. Seconds into the ride clip.",
        f"constexpr float kGateCloseMid = {f(d['gate_close_mid'])}, kGateOpenMid = {f(d['gate_open_mid'])};",
        "// Gate pair (0 = A: _01/_02, 1 = B: _11/_12) closing at the start and opening at the end of clips 0, 1, 2.",
        f"constexpr uint8_t kClosingPair[3] = {u8(d['closing_pair'])};",
        f"constexpr uint8_t kOpeningPair[3] = {u8(d['opening_pair'])};",
        "// Top doorway hand-off (KB #42): source HKX m10_02 h0017B2 doorway floors (y 28.463) end at x "
        f"{d['seam_source']['firelink_floor_end_x']:.3f},",
        f"// m10_01 h1024B1 (y 28.468) starts at x {d['seam_source']['burg_floor_start_x']:.3f}; the line is the "
        "middle of that overlap, the margin keeps",
        "// each side's trigger on its own floor. z: the two doorways (h0017B2 floors "
        f"{d['seam_source']['doorway_z'][0]:.3f}..{d['seam_source']['doorway_z'][1]:.3f}).",
        "// Height band: the 0.75 m vertical limit of crossesBurgSeam (src/runtime/burg_transition.h).",
        f"constexpr float kSeamX = {f(d['seam_x'])}, kSeamMargin = {f(d['seam_margin'])};",
        f"constexpr float kSeamZ[2] = {{{f(d['seam_z'][0])}, {f(d['seam_z'][1])}}};",
        f"constexpr float kSeamY = {f(d['seam_y'])}, kSeamYBand = {f(d['seam_y_band'])};",
        "// FLVER dummies of the TAE PlaySound (129) events: 100 (parent _00), 101 (_10), 102 (dummy). They have no",
        "// attach bone and stay fixed in model space (DSA DMY1 on the root bone).",
        f"constexpr uint16_t kSoundDummy[3] = {u8(d['sound_dummies'])};",
        "} // namespace ds::gameplay::firelink_lift_source",
        ""])


def export(game: Path, bundle_maps: Path, output: Path, cache: Path, tex3ds: Path) -> dict:
    """The firelink-lift recipe step. Reads <bundle_maps>/<map>/ (m10_02 and m10_01; read only) and writes
    <output>/<map>/ in the same layout:
      m10_02: objs/o1460 (export_object), scene.dsm (o1460's static draw hidden), collision.dsc (o1460_0000 split,
              GroupSwitch planes zone-only, the m10_01 doorway strip) and collision.bvh (leaf 4, PA/PB travel swept);
      m10_01: objs/o1460 (export_burg_copy: the posed copy, no collision), collision.dsc (the m10_02 doorway strip)
              and collision.bvh (rebuilt with the map's breakables leaf size, the Parish gate swept when the bundle
              has objs/o1201 already).
    Later steps keep both: parish-gate sweeps the m10_01 BVH it reads, breakables appends parts after these and
    re-sweeps the moving parts (breakable_pack.sweep_moving_parts)."""
    from soulstruct.darksouls1r.maps import MSB
    from .. import breakable_pack as BP
    from ..breakable_collision import intact_physics
    from ..bvh import build_bvh
    game, bundle_maps, output = Path(game), Path(bundle_maps), Path(output)
    source = {m: bundle_maps / m for m in (MAP, BURG)}
    target = {m: output / m for m in (MAP, BURG)}
    for m in (MAP, BURG):
        if target[m].resolve() == source[m].resolve():
            raise ValueError("--output must differ from the bundle (the bundle is read only)")
        target[m].mkdir(parents=True, exist_ok=True)
    report = {"object": export_object(game, target[MAP], cache, tex3ds),
              "burg_copy": export_burg_copy(game, source[BURG], target[BURG], cache, tex3ds)}
    dsa = (target[MAP] / "objs" / MODEL / f"{MODEL}.dsa").read_bytes()
    msb = MSB.from_path(game / "map/MapStudio" / (MAP + ".msb"))
    firelink = split_collision((source[MAP] / "collision.dsc").read_bytes(), intact_physics(game / "obj", MODEL, {}),
                               source_part(msb), dsa)
    firelink = C.mark_zone_only(firelink)
    burg, firelink = doorway_strips((source[BURG] / "collision.dsc").read_bytes(), firelink)
    # Where each map's moving-object DSAs are after this step: o1460 is written here; o1201 stays in the bundle.
    objects_dir = {MAP: target[MAP], BURG: source[BURG]}
    for m, coll in ((MAP, firelink), (BURG, burg)):
        bvh, stats = build_bvh(coll, BP.BVH_LEAF_SIZE.get(m, 4))
        bvh, sweeps = BP.sweep_moving_parts(coll, bvh, objects_dir[m])
        errors = validate_bvh_bytes(bvh, coll)["errors"]
        if errors:
            raise ValueError(f"{m}: collision.bvh invalid: {errors[:5]}")
        (target[m] / "collision.dsc").write_bytes(coll)
        (target[m] / "collision.bvh").write_bytes(bvh)
        info = F.read_collision(coll)
        names = [p[0].split(b"\0")[0].decode() for p in info.section("CPRT", F.COLL_PART)]
        strip = (BURG_STRIP if m == MAP else FIRELINK_STRIP)[1]
        tri_part = np.frombuffer(info.section("CTRI")[0], dtype=burg_taurus_route.TRI_DTYPE)["part"]
        report[m] = {"parts": len(names), "triangles": int(len(tri_part)), "bvh": stats, "sweeps": sweeps,
                     "strip": {"part": strip, "triangles": int((tri_part == names.index(strip)).sum())}}
    if set(report[MAP]["sweeps"]) != set(PLATFORM_BODIES):
        raise ValueError(f"{MAP}: lift platforms not swept: {report[MAP]['sweeps']}")
    (target[MAP] / "scene.dsm").write_bytes(hide_static((source[MAP] / "scene.dsm").read_bytes()))
    report["stroke"] = list(stroke(dsa))
    report["files"] = [{"path": str(p.relative_to(output)), "bytes": p.stat().st_size,
                        "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
                       for p in sorted(output.rglob("*")) if p.is_file()]
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", type=Path, required=True, help="original game root")
    ap.add_argument("--bundle-maps", type=Path, help="maps folder of the bundle so far (read only)")
    ap.add_argument("--output", type=Path, help="maps folder receiving the overlay (with --bundle-maps)")
    ap.add_argument("--header", type=Path, help="write firelink_lift_source.h here")
    ap.add_argument("--cache", type=Path, required=True, help="texture conversion cache")
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--report", type=Path, help="JSON report of the step")
    a = ap.parse_args(argv)
    if (a.bundle_maps is None) != (a.output is None) or not (a.output or a.header):
        ap.error("give --bundle-maps with --output, and/or --header")
    report = {}
    with tempfile.TemporaryDirectory() as tmp:
        if a.output:
            report = export(a.game, a.bundle_maps, a.output, a.cache, a.tex3ds)
            dsa = a.output / MAP / "objs" / MODEL / f"{MODEL}.dsa"
        else:   # the header alone needs the exported DSA (clip keys, bones, dummies)
            export_object(a.game, Path(tmp), a.cache, a.tex3ds)
            dsa = Path(tmp) / "objs" / MODEL / f"{MODEL}.dsa"
        if a.header:
            a.header.parent.mkdir(parents=True, exist_ok=True)
            a.header.write_text(header(extract(a.game, dsa.read_bytes())))
    if a.report:
        a.report.parent.mkdir(parents=True, exist_ok=True)
        a.report.write_text(json.dumps(report, indent=1, default=str) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "files"}, indent=1, default=str))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
