"""Skinned characters: chrbnd FLVER + anibnd Havok skeleton/animations + TAE events -> <model>.dsa.

- Geometry: skinned FLVER meshes (bind pose, model space), split into batches whose bone palette fits
  the PICA200 uniform budget (28 3x4 matrices), 24-byte vertices with up to 4 influences.
- Skeleton: FLVER bones exported in topological order. Bones present in the Havok skeleton are
  animated and use the Havok hierarchy (it differs from the FLVER one for a few bones); the others
  (dummies, weapon nodes) keep their bind pose relative to their FLVER parent. Inverse bind matrices
  come from the FLVER bind pose, which the vertices are authored in.
- Animations: decoded by soulstruct-havok (spline -> per-frame TRS), converted to runtime space,
  quantised to 16-byte keys. Root XZ motion is locked so animations play in place.
- TAE: DS1 (version 0x1000B, 32-bit offsets) is parsed here; Soulstruct 2.6 only reads the 64-bit
  format of later games. Events keep their original type id, times and raw parameter bytes.

All conversion happens in game space; `coords.MIRROR` (Z flip) is applied at the end, exactly as for
map geometry: mirrored rotation quaternion = (-x, -y, z, w), mirrored matrix = S M S.
"""
from __future__ import annotations

import dataclasses
import logging
import math
import re
import struct
from dataclasses import dataclass, field
from pathlib import Path
from types import SimpleNamespace

import numpy as np

from . import character_levels as L
from . import coords
from . import formats as F
from . import geometry as G
from . import ring_body
from . import textures as T
from .materials import classify, texture_stem
from .profiles import Profile

_LOG = logging.getLogger(__name__)
S_MIRROR = np.diag([1.0, 1.0, -1.0])
DEFAULT_ANIMS = (0, 200, 201, 202, 203, 2000, 3000, 3001, 3002, 7000, 7001, 9000)
BLADE_RADIUS = 0.12   # metres around a held weapon's blade segment (HITV)
MESH_BLADE_SHARE = 0.8        # an NPC's '#NN#' mesh is a held weapon when this share of its vertices follows one bone
MESH_BLADE_MIN_LENGTH = 0.4   # m along the mesh's main axis


# ------------------------------------------------------------------------------------------------
# TAE (Dark Souls / Remastered, version 0x1000B)

@dataclass
class TaeEventData:
    type: int
    start: float
    end: float
    params: bytes


class TaeError(ValueError):
    pass


def parse_tae_ds1(data: bytes) -> dict[int, list[TaeEventData]]:
    """animation id -> events. Layout verified on c2500.tae (DSR):
    header: magic 'TAE ', u32 0, u32 version 0x1000B, u32 file size, ..., @0x54 u32 animation count,
    @0x58 u32 offset of (u32 id, u32 offset) pairs; animation header: event count, event header
    offset, group count, group offset, time count, time offset, file-info offset (7 x u32);
    event header: start-time offset, end-time offset, data offset (3 x u32); data: i32 type,
    u32 parameter offset (data + 8), parameters (size inferred from the next data block)."""
    if data[:4] != b"TAE ":
        raise TaeError("not a TAE file")
    version, size = struct.unpack_from("<II", data, 8)
    if version != 0x1000B:
        raise TaeError(f"unsupported TAE version 0x{version:X} (expected DS1 0x1000B)")
    if size != len(data):
        raise TaeError("TAE size mismatch")
    count, table = struct.unpack_from("<II", data, 0x54)
    anims: dict[int, list[TaeEventData]] = {}
    data_offsets: list[int] = []
    raw: list[tuple[int, int, float, float, int, int]] = []
    for i in range(count):
        anim_id, off = struct.unpack_from("<II", data, table + 8 * i)
        ev_count, ev_off = struct.unpack_from("<II", data, off)
        anims.setdefault(anim_id, [])
        for k in range(ev_count):
            so, eo, do = struct.unpack_from("<3I", data, ev_off + 12 * k)
            start = struct.unpack_from("<f", data, so)[0]
            end = struct.unpack_from("<f", data, eo)[0]
            etype, poff = struct.unpack_from("<iI", data, do)
            # Source a72:4310 and a91:5103 end with type16's empty
            # eight-byte event body. Its null parameter pointer is intentional.
            if poff != do + 8 and not (etype == 16 and poff == 0):
                raise TaeError(f"anim {anim_id} event {k}: unexpected parameter offset")
            raw.append((anim_id, etype, start, end, do, poff))
            data_offsets.append(do)
    ends = sorted(set(data_offsets)) + [len(data)]
    nxt = {o: ends[i + 1] for i, o in enumerate(ends[:-1])}
    for anim_id, etype, start, end, do, poff in raw:
        psize = max(0, min(nxt[do] - poff, 256)) if poff else 0
        anims[anim_id].append(TaeEventData(etype, start, end, data[poff:poff + psize]))
    return anims


def tae_full_imports_ds1(data: bytes) -> dict[int, int]:
    """DS1 type-1 mini-headers import both motion and all events.

    Layout: SoulsFormats TAE.Animation.AnimMiniHeader.ImportOtherAnim. Source
    IDs remain absolute and can refer to another aXX group. Partial imports
    from standard mini-headers are outside this helper's supported contract.
    """
    if len(data)<0x5c:
        raise TaeError('truncated TAE header')
    count, table = struct.unpack_from('<II', data, 0x54)
    if table > len(data) or count > (len(data) - table) // 8:
        raise TaeError('animation table outside TAE')
    parse_tae_ds1(data)
    imports = {}
    for i in range(count):
        aid, off = struct.unpack_from('<II', data, table + 8 * i)
        if off > len(data) - 28:
            raise TaeError('animation header outside TAE')
        info = struct.unpack_from('<I', data, off + 24)[0]
        if info > len(data) - 8:
            raise TaeError('animation mini-header outside TAE')
        kind, inner = struct.unpack_from('<II', data, info)
        if kind != 1:
            continue
        if inner > len(data) - 12:
            raise TaeError('animation import outside TAE')
        # inner points at the filename pointer, followed by source ID and Unknown.
        source = struct.unpack_from('<i', data, inner + 4)[0]
        if source < 0:
            raise TaeError('negative animation import ID')
        imports[aid] = source
    return imports


def tae_hkx_imports_ds1(data: bytes, skip_empty: bool = False) -> dict[int, int]:
    """Standard mini-header ImportsHKX: import motion only, retaining local events.

    skip_empty leaves out an import flag with source ID -1 (a103.tae has one: the clip keeps its own
    HKX); without it such a header is an error.

    DS1 layout: filename pointer, three byte booleans + padding, signed source ID.
    Type-1 imports deliberately remain the separate full-import contract above.
    """
    if len(data)<0x5c:
        raise TaeError('truncated TAE header')
    parse_tae_ds1(data)
    count, table = struct.unpack_from('<II', data, 0x54)
    if table > len(data) or count > (len(data)-table)//8:
        raise TaeError('animation table outside TAE')
    imports = {}
    for i in range(count):
        aid, off = struct.unpack_from('<II', data, table+8*i)
        if off > len(data)-28:
            raise TaeError('animation header outside TAE')
        info = struct.unpack_from('<I', data, off+24)[0]
        if info > len(data)-8:
            raise TaeError('animation mini-header outside TAE')
        kind, inner = struct.unpack_from('<II', data, info)
        if kind != 0:
            continue
        if inner > len(data)-12:
            raise TaeError('standard animation header outside TAE')
        loop, imported, delayed, padding = struct.unpack_from('<4B', data, inner+4)
        if loop>1 or imported>1 or delayed>1 or padding:
            raise TaeError('unsupported standard animation flags')
        if imported:
            source = struct.unpack_from('<i', data, inner+8)[0]
            if source < 0:
                if skip_empty and source == -1:
                    continue
                raise TaeError('negative HKX-only import ID')
            imports[aid] = source
    return imports


# ------------------------------------------------------------------------------------------------
# Maths helpers

def quat_from_matrix(r: np.ndarray) -> np.ndarray:
    """(x, y, z, w) from a 3x3 rotation matrix (column-vector convention)."""
    m = r
    tr = m[0, 0] + m[1, 1] + m[2, 2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, 0.25 * s]
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = math.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        q = [0.25 * s, (m[0, 1] + m[1, 0]) / s, (m[0, 2] + m[2, 0]) / s, (m[2, 1] - m[1, 2]) / s]
    elif m[1, 1] > m[2, 2]:
        s = math.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        q = [(m[0, 1] + m[1, 0]) / s, 0.25 * s, (m[1, 2] + m[2, 1]) / s, (m[0, 2] - m[2, 0]) / s]
    else:
        s = math.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        q = [(m[0, 2] + m[2, 0]) / s, (m[1, 2] + m[2, 1]) / s, 0.25 * s, (m[1, 0] - m[0, 1]) / s]
    q = np.array(q)
    return q / np.linalg.norm(q)


def quat_to_matrix(q) -> np.ndarray:
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mirror_t(t) -> np.ndarray:
    return np.array([t[0], t[1], -t[2]], dtype=np.float64)


def mirror_q(q) -> np.ndarray:
    return np.array([-q[0], -q[1], q[2], q[3]], dtype=np.float64)


def mat4(t, r, s=(1.0, 1.0, 1.0)) -> np.ndarray:
    m = np.eye(4)
    m[:3, :3] = np.asarray(r, dtype=np.float64) * np.asarray(s, dtype=np.float64)
    m[:3, 3] = np.asarray(t, dtype=np.float64)
    return m


# ------------------------------------------------------------------------------------------------
# Conversion

@dataclass
class CharacterResult:
    model: str
    stats: dict = field(default_factory=dict)


# entries of a split texture binder (<model>.chrtpfbhd in the chrbnd + <model>.chrtpfbdt): plain or DCX
# compressed TPFs (c2239, the Asylum Demon's body, has only *.tpf.dcx)
SPLIT_TPF_SUFFIXES = (".tpf", ".tpf.dcx")


def motion_archives(model: str) -> tuple[str, str]:
    """The file with a character's skeleton, TAE and clips, and the one three of them (c3530, c4510, c5250) keep more
    clips in: the game loads it later (delayload_<model>_<model>.txt)."""
    return f"{model}.anibnd.dcx", f"{model}_{model}.anibnd.dcx"


def _load_binders(chr_dir: Path, model: str):
    from soulstruct.containers import Binder, TPF
    chrbnd = Binder.from_path(chr_dir / f"{model}.chrbnd.dcx")
    first, later = (chr_dir / name for name in motion_archives(model))
    anibnd = Binder.from_path(first)
    if later.is_file():
        anibnd.entries.extend(e for e in Binder.from_path(later).entries if e.name.lower().endswith(".hkx"))
    flver_e = next((e for e in chrbnd.entries if e.name.lower().endswith(".flver")), None)
    if flver_e is None:
        raise ValueError(f"{model}: no FLVER in chrbnd")
    tpfs = [TPF.from_bytes(e.data) for e in chrbnd.entries if e.name.lower().endswith(".tpf")]
    bhd = next((e for e in chrbnd.entries if e.name.lower().endswith(".chrtpfbhd")), None)
    bdt = chr_dir / f"{model}.chrtpfbdt"
    if bhd is not None and bdt.exists():
        split = Binder.from_bytes(bhd.data, bdt.read_bytes())
        tpfs += [TPF.from_bytes(e.data) for e in split.entries if e.name.lower().endswith(SPLIT_TPF_SUFFIXES)]
    return chrbnd, anibnd, flver_e, tpfs


def _load_binders_textures_only(chr_dir: Path, model: str):
    from soulstruct.containers import Binder, TPF
    chrbnd = Binder.from_path(chr_dir / f"{model}.chrbnd.dcx")
    tpfs = [TPF.from_bytes(e.data) for e in chrbnd.entries if e.name.lower().endswith(".tpf")]
    bhd = next((e for e in chrbnd.entries if e.name.lower().endswith(".chrtpfbhd")), None)
    bdt = chr_dir / f"{model}.chrtpfbdt"
    if bhd is not None and bdt.exists():
        split = Binder.from_bytes(bhd.data, bdt.read_bytes())
        tpfs += [TPF.from_bytes(e.data) for e in split.entries if e.name.lower().endswith(SPLIT_TPF_SUFFIXES)]
    return chrbnd, None, None, tpfs


def _root_motion(ac) -> np.ndarray | None:
    """Root motion Havok extracted from the clip (hkaDefaultAnimatedReferenceFrame samples, evenly spaced
    over the duration) in runtime model space relative to the first sample: (n, 4) x, y, z, yaw."""
    try:
        em = ac.hkx_container.animations[0].extractedMotion
        samples = em.referenceFrameSamples if em is not None else None
    except (AttributeError, IndexError):
        return None
    if samples is None or len(samples) < 2:
        return None
    s = np.array([[float(v) for v in x][:4] for x in samples], dtype=np.float64)
    s[:, :3] -= s[0, :3]
    s[:, 3] -= s[0, 3]
    s[:, 2] *= -1.0  # mirror Z like the bone translations
    s[:, 3] *= -1.0  # a rotation about +y changes sign with the mirror
    return s if np.all(np.isfinite(s)) else None


def quantize_skin_weights(weights: np.ndarray) -> np.ndarray:
    """Normalized four-influence weights, exact byte sum, zero influences stay zero."""
    w=np.asarray(weights,dtype=np.float64)
    if w.ndim!=2 or w.shape[1]!=4 or not np.isfinite(w).all() or (w<0).any() or not np.allclose(w.sum(1),1):
        raise ValueError('expected normalized nonnegative skin weights')
    bw=np.floor(w*255+0.5).astype(np.int64)
    bw[np.arange(len(w)),np.argmax(w,axis=1)]+=255-bw.sum(1)
    return np.where(w>0,bw,0).astype(np.uint8)

def mesh_blade(pos: np.ndarray, bones: np.ndarray, weights: np.ndarray):
    """(bone, a, b): the segment along the main axis of a mesh that one bone carries, or None when no bone
    carries MESH_BLADE_SHARE of its vertices or it is shorter than MESH_BLADE_MIN_LENGTH. NPC weapons
    are '#NN#' meshes in the character's own FLVER, without the blade dummies of the player's weapons."""
    if len(pos) < 2:
        return None
    dom = bones[np.arange(len(bones)), np.argmax(weights, axis=1)]
    vals, counts = np.unique(dom, return_counts=True)
    k = int(np.argmax(counts))
    if counts[k] < MESH_BLADE_SHARE * len(dom):
        return None
    pts = pos[dom == vals[k]]
    centre = pts.mean(0)
    axis = np.linalg.svd(pts - centre, full_matrices=False)[2][0]
    t = (pts - centre) @ axis
    if t.max() - t.min() < MESH_BLADE_MIN_LENGTH:
        return None
    return int(vals[k]), centre + axis * t.min(), centre + axis * t.max()


def _anim_id(entry_name: str) -> int | None:
    stem = entry_name.replace("\\", "/").split("/")[-1].split(".")[0].lower()  # a00_0200
    if not stem.startswith("a") or "_" not in stem:
        return None
    try:
        return int(stem[1:].replace("_", ""))
    except ValueError:
        return None


def projectile_dummy_refs(anibnd, anim_ids):
    """Only inspect the TAE groups of exported clips, using absolute clip IDs.

    Assembled c0000 includes many unrelated groups, some with unsupported
    layouts. Those cannot supply this resource's projectiles. A malformed
    selected group still fails conversion; it is not silently skipped.
    """
    entries = [e for e in anibnd.entries if e.name.lower().endswith('.tae')]
    groups = {}
    for entry in entries:
        mt = re.fullmatch(r'a(\d+)\.tae', entry.name.replace('\\', '/').split('/')[-1].lower())
        if mt:
            groups[int(mt.group(1))] = entry
    selected = {}
    for aid in anim_ids:
        if len(entries) > 1 and aid // 10000 in groups:
            key, local, entry = aid // 10000, aid % 10000, groups[aid // 10000]
        elif entries:
            key, local, entry = 'single', aid, entries[0]
        else:
            continue
        if key not in selected:
            selected[key] = (entry, set())
        selected[key][1].add(local)
    refs = set()
    for entry, clips in selected.values():
        events = parse_tae_ds1(bytes(entry.data))
        for aid in clips:
            refs.update(struct.unpack_from('<i', e.params)[0] for e in events.get(aid, ())
                        if e.type == 2 and len(e.params) >= 12)
    return refs


def grow_radius(dsa: bytes, metres: float) -> bytes:
    """The same model with a drawing radius `metres` longer: its clips carry it that far from its bind pose."""
    from .collision_roles import update_crc
    out = bytearray(dsa)
    at = F.read_character(dsa).sections["INFO"][0] + struct.calcsize("<8sHH12f")
    struct.pack_into("<f", out, at, struct.unpack_from("<f", out, at)[0] + metres)
    update_crc(out)
    return bytes(out)


def dim(dsa: bytes, share: float, name: bytes | None = None) -> bytes:
    """The same model with `share` of the light on its materials (all, or those called `name`)."""
    from .collision_roles import update_crc
    out = bytearray(dsa)
    at = F.read_character(dsa).sections["MATL"][0]
    for i, row in enumerate(F.read_character(dsa).section("MATL", F.MATERIAL)):
        if name is None or row[-1].rstrip(b"\0") == name:
            struct.pack_into("<f", out, at + i * F.MATERIAL.size + 12, row[-2] * share)
    update_crc(out)
    return bytes(out)


def convert_character(chr_dir: Path | None, model: str, instances: list[tuple], out_dir: Path,
                      tex_conv: T.Tex3dsConverter, profile: Profile, anim_ids=DEFAULT_ANIMS,
                      binders=None, texture_source=None, texel_scale: float = 4.0,
                      hidden_parts: set[int] | None = None, min_texture_px: int = 0,
                      obj_action: tuple | None = None, combat: dict | None = None,
                      bind_pose_clip: bool = False, simplify: tuple[float, float] | None = None,
                      skin_filter=None, detail: str = "far", dense_fur: bool = False) -> CharacterResult:
    """chr/<model>.chrbnd + anibnd -> <out_dir>/<model>.dsa and its textures. Animated objects pass
    `binders` (animated_objects.ObjectBinders) instead of a chr directory and `texture_source(stem)` ->
    DDS bytes or None for textures that live in the map's texture library, not in the model's binder.
    A player outfit passes binders with `parts` [(name, FLVER bytes)]: their meshes are skinned to the
    model's skeleton by bone name, and `hidden_parts` decides '#NN#' meshes at conversion time
    (dropped if NN is in the set, otherwise always drawn) instead of an NPC display mask.
    `min_texture_px` raises the profile's smallest diffuse size (the player is always close).
    `dense_fur`: what the game blends keeps its cover as a cutout (textures.dense_strands).
    `obj_action` (formats.CHAR_OBJ_ACTION fields) is written as the optional OACT section.
    `combat` (combat_data.combat_sections: the NpcParam row and the BehaviorParam / AtkParam_Npc rows)
    adds optional CMB1, DMY1, ATK1 and BDV1 sections. An assembled humanoid can
    explicitly select `combat['dummy_part']` and omit unsupported ragdoll export;
    it retains the source PC behavior/attack namespace without inventing an NPC row.
    `bind_pose_clip` (static debris models: no anibnd, `anim_ids` empty) gives every bone its own track and
    writes exactly one one-frame clip (id 0) holding each bone's bind pose; the runtime rejects anim_count 0.
    `simplify` (error_m, min_ratio[, lock_border=True]; debris models only) reduces every mesh with geometry.simplify_mesh,
    keeping the vertices (bones, weights, UVs) of the surviving triangles; None leaves the triangles alone.
    `binders.geometry_optional` (weapon class packs) accepts a model without drawable meshes and writes
    empty TEXT/MATL/SBAT/VDAT sections (vertex_bytes 0, zero bounds) instead of raising.
    `skin_filter` (model_reduction.Reduction) may replace the skinned meshes before they are split into draws.
    `detail` (character_levels.choose): "far" writes the surface for nearby and the lightest one (LOD1, with the
    bones' spheres in BSP1), "own" the full surface and the one for nearby (the player's pieces), "full" the full
    surface alone (a face in a close-up; debris, which `simplify` reduces itself).
    """
    from soulstruct.flver import FLVER
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX

    res = CharacterResult(model)
    chrbnd = None
    if binders is None:
        chrbnd, anibnd, flver_e, tpfs = _load_binders(chr_dir, model)
        flver = FLVER.from_bytes(flver_e.data)
    else:
        anibnd, tpfs = binders.anibnd, binders.tpfs
        flver = FLVER.from_bytes(binders.flver)
    # (name, FLVER, bone every mesh goes on or None to skin by bone name)
    part_overrides = getattr(binders, "part_flver_overrides", {})
    part_flvers = [(p[0], part_overrides.get(p[0]) or FLVER.from_bytes(p[1]), p[2] if len(p) > 2 else None) for p in getattr(binders, "parts", ())]
    part_rotations = {}
    for name, rotation in getattr(binders, "part_local_rotations", {}).items():
        r = np.asarray(rotation, dtype=np.float64)
        if (r.shape != (3, 3) or not np.isfinite(r).all() or
                not np.allclose(r.T @ r, np.eye(3)) or not np.isclose(np.linalg.det(r), 1)):
            raise ValueError(f"{name}: attachment rotation must be a proper orthonormal matrix")
        part_rotations[name] = r
    skel_e = next((e for e in anibnd.entries if "skeleton" in e.name.lower() and e.name.lower().endswith(".hkx")), None)
    reference_only = bool(getattr(binders, "remo_reference_only", False))
    # An object whose HKX skeleton reference pose differs from its FLVER bind (o1460's gates) keeps the FLVER
    # bind as every bone's static local pose, matching the inverse bind matrices.
    flver_reference = bool(getattr(binders, "flver_reference_pose", False))
    if bind_pose_clip and (tuple(anim_ids) or skel_e is not None or reference_only):
        raise ValueError(f"{model}: a bind-pose clip model has no skeleton file, no REMO flag and no clip ids")
    if skel_e is None and not reference_only and not bind_pose_clip:
        raise ValueError(f"{model}: no Skeleton.hkx in anibnd")
    if reference_only and (skel_e is not None or tuple(anim_ids)):
        raise ValueError(f"{model}: REMO-only mesh must not contain standalone animation clips")
    hk_skel = skel_e.to_binary_file(SkeletonHKX).skeleton if skel_e is not None else None
    hk_names = [b.name for b in hk_skel.bones] if hk_skel else []
    hk_index = {n: i for i, n in enumerate(hk_names)}
    hk_parent = [hk_index[b.parent.name] if b.parent is not None else -1 for b in hk_skel.bones] if hk_skel else []
    hk_ref = hk_skel.get_reference_poses() if hk_skel else {}  # reference-only objects use their FLVER hierarchy

    # --- skeleton -------------------------------------------------------------------------------
    fb = flver.bones
    nb = len(fb)
    fl_index = {b.name: i for i, b in enumerate(fb)}
    arma = flver.get_bone_tree().get_bone_armature_space_transforms()
    bind_model = [mat4(list(t), r[:, :], list(s)) for t, r, s in arma]  # game space
    # A pose holds no scale. A bone the game keeps at one scale (its FLVER's, and its skeleton's where it has one) carries
    # its vertices in full size: they leave the bind pose without that scale, and its children stand scaled away from it.
    kept_scale = [np.linalg.norm(m[:3, :3], axis=0) for m in bind_model]
    for i, b in enumerate(fb):
        if np.allclose(kept_scale[i], 1, atol=1e-3) or (
                b.name in hk_ref and not np.allclose(list(hk_ref[b.name].scale), list(b.scale), atol=0.02)):
            kept_scale[i] = np.ones(3)          # o2111: its clips play it in another size than it is built
    bind_rigid = [m if (s == 1).all() else m @ np.diag([*(1 / s), 1]) for m, s in zip(bind_model, kept_scale)]
    eff_parent = []
    for i, b in enumerate(fb):
        if b.name in hk_index:
            hp = hk_parent[hk_index[b.name]]
            eff_parent.append(fl_index.get(hk_names[hp], -1) if hp >= 0 else -1)
        else:
            eff_parent.append(b.parent_bone_index if b.parent_bone_index is not None else -1)
    # topological order (parents first)
    order, placed = [], set()
    while len(order) < nb:
        progressed = False
        for i in range(nb):
            if i not in placed and (eff_parent[i] < 0 or eff_parent[i] in placed):
                order.append(i)
                placed.add(i)
                progressed = True
        if not progressed:
            raise ValueError(f"{model}: bone hierarchy has a cycle")
    new_of = {old: k for k, old in enumerate(order)}

    bones_out = []
    for old in order:
        b = fb[old]
        p = eff_parent[old]
        if p >= 0:
            local = np.linalg.inv(bind_rigid[p]) @ bind_rigid[old]
        else:
            local = bind_rigid[old]
        if b.name in hk_index and p >= 0 and fb[p].name in hk_index and not flver_reference:
            # Animated bone: use the Havok reference pose as its static local (consistent hierarchy).
            ref = hk_ref[b.name]
            lt = np.array(list(ref.translation), dtype=np.float64) * kept_scale[p]
            lq = np.array([ref.rotation.x, ref.rotation.y, ref.rotation.z, ref.rotation.w])
        else:
            lt = local[:3, 3]
            lq = quat_from_matrix(local[:3, :3] / np.linalg.norm(local[:3, :3], axis=0))
        inv_bind = S_MIRROR @ np.linalg.inv(bind_rigid[old])[:3, :] @ np.diag([1, 1, -1, 1])
        bones_out.append(dict(parent=new_of[p] if p >= 0 else -1,
                              track=hk_index.get(b.name, -1),
                              inv_bind=inv_bind, t=mirror_t(lt), q=mirror_q(lq), name=b.name))

    if bind_pose_clip:  # one track per bone, in DSA bone order
        for k, b in enumerate(bones_out):
            b["track"] = k

    # --- hit volumes: a held weapon's blade (its dummy points 110 -> 100), on the weapon bone ----
    hit_volumes = []
    for name, pf, attach in part_flvers:
        if attach is None:
            continue
        dmy = {d.reference_id: np.array([float(v) for v in d.translate]) for d in pf.dummies}
        # A fist weapon hits with a sphere at one dummy: (its reference, radius).
        point = getattr(binders, "part_hit_points", {}).get(name)
        if point is None and (100 not in dmy or 110 not in dmy or np.linalg.norm(dmy[100] - dmy[110]) < 0.2):
            continue  # no blade (the shield's points coincide)
        first, last, radius = (point[0], point[0], point[1]) if point else (110, 100, BLADE_RADIUS)
        if name in part_rotations:
            dmy = {ref: part_rotations[name] @ at for ref, at in dmy.items()}
        m = bind_model[fl_index[attach]]
        a, b = (m[:3, :3] @ dmy[first] + m[:3, 3]) * coords.MIRROR, (m[:3, :3] @ dmy[last] + m[:3, 3]) * coords.MIRROR
        hit_volumes.append((new_of[fl_index[attach]], 0, a, b, radius, name))

    # --- combat data (optional): attacks, the dummies they use, body volumes, NpcParam ----------
    combat_secs, combat_stats = {}, None
    if combat is not None:
        from . import combat_data as CD
        combat_flver = flver
        dummy_part = combat.get('dummy_part')
        # `dummy_parts` [(part, number added to its references)]: several held weapons share their dummies' numbers.
        sources, points = combat.get('dummy_parts') or ([(dummy_part, 0)] if dummy_part is not None else []), []
        for chosen, moved in sources:
            selected = [(p, attach) for name, p, attach in part_flvers if name == chosen]
            if len(selected) != 1 or selected[0][1] not in fl_index:
                raise ValueError(f'{model}: combat dummy part {chosen} needs one valid attachment')
            part, attach = selected[0]
            bone = fl_index[attach]
            found = CD.attached_dummy_source(part, bone, bind_model[bone], part_rotations.get(chosen)).dummies
            points += [SimpleNamespace(**{**vars(d), 'reference_id': d.reference_id + moved}) for d in found]
        if sources:
            if combat.get('body_dummies'):   # the body's own points where no weapon has the number
                taken = {d.reference_id for d in points}
                points += [d for d in flver.dummies if d.reference_id not in taken]
            combat_flver = SimpleNamespace(dummies=points)
            dummy_part = sources[0][0]
        if chrbnd is None and (dummy_part is None or combat.get('export_ragdoll', True)):
            raise ValueError(f"{model}: combat data needs the model's chrbnd or an explicit weapon dummy source without ragdoll")
        # TAE BulletBehavior names a spawn dummy even though BulletParam has no melee hit volume.
        projectile_dummies = projectile_dummy_refs(anibnd, anim_ids)
        if combat.get('skip_missing_points'):  # c5280 names dummy 52, which its model has not: nothing leaves from there
            projectile_dummies &= {int(d.reference_id) for d in combat_flver.dummies}
        combat_with_dummies = dict(combat, extra_dummy_refs=projectile_dummies |
                                  set(combat.get('extra_dummy_refs', ())))
        combat_secs, combat_stats = CD.combat_sections(model, chrbnd, combat_flver, fl_index, bind_model, new_of, combat_with_dummies)
        if dummy_part is not None:
            combat_stats['dummy_part'] = dummy_part

    # --- textures & materials -------------------------------------------------------------------
    lib = {}
    for tpf in tpfs:
        for tex in tpf.textures:
            lib.setdefault(tex.stem.lower(), tex)
    # Source-generated player textures (FaceGen BMP) go through the same ETC1 conversion.
    for name, image in getattr(binders, "texture_images", {}).items():
        image = np.asarray(image)
        if image.dtype != np.uint8 or image.ndim != 3 or image.shape[2] != 4 or not min(image.shape[:2]):
            raise ValueError(f"{model}: texture image {name} must be nonempty RGBA8")
        lib.setdefault(name, SimpleNamespace(image=image))
    # Some characters share a texture-only binder (hollows: c2500 uses c2509.chrbnd). Load the binder
    # named after any missing texture's cXXXX prefix.
    wanted = {texture_stem(t.path) for f in [flver] + [pf for _, pf, _ in part_flvers] for m in f.meshes
              for t in m.material.textures if t.path}
    extra_sources = []
    for name in sorted(wanted - set(lib)):
        mt = re.match(r"(c\d{4})", name)
        if chr_dir is None or not mt or mt.group(1) == model or mt.group(1) in extra_sources:
            continue
        if not (chr_dir / f"{mt.group(1)}.chrbnd.dcx").exists():
            continue
        try:
            _, _, _, more = _load_binders_textures_only(chr_dir, mt.group(1))
        except Exception as ex:  # keep going: the mesh is skipped and reported
            _LOG.warning("texture binder %s: %s", mt.group(1), ex)
            continue
        extra_sources.append(mt.group(1))
        for tpf in more:
            for tex in tpf.textures:
                lib.setdefault(tex.stem.lower(), tex)
    if chr_dir is not None and wanted - set(lib):  # a person inside a creature (c2711's captives) has everybody's skin
        from .player import shared_body_tpfs
        for tpf in shared_body_tpfs(chr_dir.parent):
            for tex in tpf.textures:
                lib.setdefault(tex.stem.lower(), tex)
    if texture_source is not None:
        for name in sorted(wanted - set(lib)):
            data = texture_source(name)
            if data is not None:
                lib[name] = SimpleNamespace(data=data)

    # --- meshes -> palette batches ----------------------------------------------------------------
    pos_all, batches_src = [], []
    mat_keys: dict[tuple, int] = {}
    materials, tex_names = [], []
    blended = set()          # diffuse textures the game blends and the port cuts out
    material_sources = []
    material_specular = []   # per material: the g_Specular of the mesh that made it
    specular_bases = {}      # (diffuse, specular) -> derived texture (material_source.specular_base_colour)
    skipped = []
    usage: dict[str, G.TexUsage] = {}
    decoded = {}

    def image(name):
        if name not in decoded:
            source = lib[name]
            decoded[name] = source.image if hasattr(source, "image") else T.decode_dds(bytes(source.data))[0]
        return decoded[name]
    # (mesh id, mesh, part bone index -> model bone index or -1; None for the model's own meshes)
    mesh_list = [(mi, mesh, None) for mi, mesh in enumerate(flver.meshes)]
    for name, pf, attach in part_flvers:
        if attach is not None:  # a held weapon: rigid meshes in the weapon bone's frame
            if attach not in fl_index:
                raise ValueError(f"{name}: the skeleton has no bone {attach}")
            remap = np.full(max(1, len(pf.bones)), fl_index[attach], dtype=np.int64)
            mesh_list += [(f"{name}:{mi}", mesh, remap) for mi, mesh in enumerate(pf.meshes)]
            continue
        # by name; a bone the skeleton lacks follows its nearest ancestor that it has (FG_A_0000's eye
        # bones -> Head), -1 if none
        remap = []
        for bone in pf.bones:
            j, hops = bone, 0
            while j is not None and j.name not in fl_index and hops < len(pf.bones):
                pi = j.parent_bone_index
                j = pf.bones[pi] if pi is not None and 0 <= pi < len(pf.bones) else None
                hops += 1
            remap.append(fl_index[j.name] if j is not None and j.name in fl_index else -1)
        remap = np.array(remap or [-1], dtype=np.int64)
        mesh_list += [(f"{name}:{mi}", mesh, remap) for mi, mesh in enumerate(pf.meshes)]
    from .material_source import (load_material_params, character_diffuse_gain, character_specular_gain,
                                  median_texel_luma, specular_base_colour, specular_base_texture_name)
    game_root = chr_dir.parent if chr_dir is not None else getattr(binders, 'game_root', None)
    source_params = load_material_params(game_root, [mesh.material.mat_def_path for _,mesh,_ in mesh_list]) \
        if game_root is not None else {}
    from pathlib import PureWindowsPath
    for mi, mesh, remap in mesh_list:
        fs = next((f for f in mesh.face_sets if f.flags == 0), mesh.face_sets[0])  # the textures' sizes follow it
        tris = fs.triangulate(mesh.can_use_0xffff_separators).astype(np.int64)
        if mesh.invalid_layout or len(tris) == 0:
            skipped.append((mi, "invalid layout" if mesh.invalid_layout else "no triangles"))
            continue
        # FLVER materials named '#NN#', often with a description behind it (FC_M_0000: '#15# back of the head'),
        # are optional parts (weapons, shields, captives) shown when bit NN of the instance's NpcParam
        # modelDispMask is set; everything else is always drawn.
        mm = re.match(r"#(\d+)#", mesh.material.name.strip())
        mask_bit = int(mm.group(1)) if mm else -1
        if hidden_parts is not None and mask_bit >= 0:
            if mask_bit in hidden_parts:
                skipped.append((mi, f"#{mask_bit}# hidden by the outfit"))
                continue
            mask_bit = -1
        if binders is not None:
            mask_bit = getattr(binders, "part_display_bits", {}).get(str(mi).split(":")[0], mask_bit)
            mask_bit = getattr(binders, "mesh_display_bits", {}).get(str(mi), mask_bit)
        textures = {t.texture_type: texture_stem(t.path) for t in mesh.material.textures if t.path}
        if "facegen" in mesh.material.mat_def_path.lower() and textures.get("g_Diffuse_2"):
            # FaceGen's diffuse is generated at runtime (the file holds a 16 x 16 skin tone); the second
            # diffuse is the original face
            textures["g_Diffuse"] = textures["g_Diffuse_2"]
        overrides = getattr(binders, "part_diffuse_overrides", {}).get(str(mi).split(":", 1)[0], {})
        diffuse = textures.get("g_Diffuse")
        if diffuse in overrides:
            textures["g_Diffuse"] = overrides[diffuse]
        info = classify(mesh.material.mat_def_path, textures, fs.use_backface_culling, 1)
        if info.key is None or info.key.diffuse not in lib:
            skipped.append((mi, info.skip_reason or f"diffuse {info.key.diffuse} not found"))
            continue
        v = mesh.vertices
        pos = np.asarray(v["position"], dtype=np.float64)[:, :3]
        nrm = np.asarray(v["normal"], dtype=np.float64)[:, :3]
        uv = np.asarray(v["uv_0"], dtype=np.float64)[:, :2]
        local_idx = np.asarray(v["bone_indices"], dtype=np.int64)[:, :4]
        weights = np.asarray(v["bone_weights"], dtype=np.float64)[:, :4] if "bone_weights" in v.dtype.names \
            else np.tile([1.0, 0, 0, 0], (len(v), 1))
        palette = np.asarray(mesh.bone_indices, dtype=np.int64) if mesh.bone_indices is not None \
            else np.zeros(1, np.int64)
        gidx = palette[np.clip(local_idx, 0, len(palette) - 1)]
        if remap is not None:
            gidx = remap[np.clip(gidx, 0, len(remap) - 1)]
            if np.any((gidx < 0) & (weights > 0)):
                skipped.append((mi, "weighted to a bone the skeleton lacks"))
                continue
            gidx = np.maximum(gidx, 0)
        part_name = str(mi).split(":", 1)[0]
        if part_name in part_rotations:
            pos = pos @ part_rotations[part_name].T
            nrm = nrm @ part_rotations[part_name].T
        if not mesh.is_dynamic or part_name in getattr(binders, "rigid_part_attachments", ()):
            # Rigid mesh: each vertex is local to its own bone (its first bone index; a double door's
            # one mesh holds both leaves, each on its hinge bone); move it into model space, weight 1
            # on that bone.
            for bone in np.unique(gidx[:, 0]):
                sel = gidx[:, 0] == bone
                m = bind_model[bone]
                pos[sel] = pos[sel] @ m[:3, :3].T + m[:3, 3]
                nrm[sel] = nrm[sel] @ m[:3, :3].T
            weights = np.tile([1.0, 0, 0, 0], (len(v), 1))
        bone_new = np.vectorize(lambda o: new_of[int(o)])(gidx)
        w_sum = weights.sum(1, keepdims=True)
        weights = np.where(w_sum > 0, weights / np.maximum(w_sum, 1e-9), [[1.0, 0, 0, 0]])
        # runtime space
        pos_rt = pos * coords.MIRROR
        if simplify is not None:
            # The reducer only rewrites indices; the unreferenced vertices drop out when the batches are built
            # (G._optimise takes np.unique of the used indices), so they never reach the DSA.
            cutout = SimpleNamespace(triangles=tris, positions=pos_rt, alpha_cutout=info.key.blend == F.BLEND_ALPHATEST,
                                     material=SimpleNamespace(key=None))
            tris = G.simplify_mesh(cutout, simplify[0], simplify[1], lock_border=bool(simplify[2]) if len(simplify) > 2 else True)[0].astype(np.int64)
            detail = "full"
        if chr_dir is not None and hidden_parts is None and mask_bit >= 0:
            # an NPC's optional weapon: hit volume along the mesh, active with its display-mask bit
            blade = mesh_blade(pos_rt, bone_new, weights)
            if blade is not None:
                hit_volumes.append((blade[0], mask_bit + 1, blade[1], blade[2], BLADE_RADIUS, f"{model}#{mask_bit:02d}"))
        nrm_rt = nrm * coords.MIRROR
        nrm_rt /= np.maximum(np.linalg.norm(nrm_rt, axis=1, keepdims=True), 1e-9)
        uv_gl = np.column_stack([uv[:, 0], 1.0 - uv[:, 1]])
        blend = info.key.blend if info.key.blend != F.BLEND_ALPHA else F.BLEND_ALPHATEST
        if dense_fur and info.key.blend == F.BLEND_ALPHA:
            blended.add(info.key.diffuse)
        mtd_name = PureWindowsPath(mesh.material.mat_def_path).name.lower()
        # Some DSR metal keeps its colour in g_Specular over a black g_Diffuse (c3460's armour), which
        # this diffuse-only renderer drew black: draw diffuse + specular with the MTD specular gain.
        # Models from chr/ only; assembled outfits and objects keep their export (not reviewed).
        specular = textures.get("g_Specular", "")
        centroids = uv[tris].mean(axis=1)
        specular_colour = (chr_dir is not None and specular in lib
                           and median_texel_luma(image(info.key.diffuse), centroids) < 1
                           and image(specular).shape == image(info.key.diffuse).shape
                           and median_texel_luma(image(specular), centroids) >= 1)
        if specular_colour:
            gain, gain_status = character_specular_gain(source_params.get(mtd_name, {}))
            specular_bases[(info.key.diffuse, specular)] = specular_base_texture_name(info.key.diffuse, specular)
        else:
            gain, gain_status = character_diffuse_gain(source_params.get(mtd_name, {}))
        key = (info.key.diffuse, blend, info.key.cull, mask_bit, gain, specular if specular_colour else None)
        if key not in mat_keys:
            mat_keys[key] = len(materials)
            if info.key.diffuse not in tex_names:
                tex_names.append(info.key.diffuse)
            materials.append([info.key.diffuse, F.MAT_LIT, blend, info.key.cull, mesh.material.name, mask_bit, gain])
            material_specular.append(specular)
            material_sources.append({'material':mesh.material.name,'mtd':mtd_name,
                                     'diffuse_gain':gain,'status':gain_status,
                                     **({'colour':'g_Diffuse + g_Specular'} if specular_colour else {})})
        a, b, c = pos_rt[tris[:, 0]], pos_rt[tris[:, 1]], pos_rt[tris[:, 2]]
        wa = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
        ua, ub, uc = uv_gl[tris[:, 0]], uv_gl[tris[:, 1]], uv_gl[tris[:, 2]]
        uva = 0.5 * np.abs((ub[:, 0] - ua[:, 0]) * (uc[:, 1] - ua[:, 1]) - (uc[:, 0] - ua[:, 0]) * (ub[:, 1] - ua[:, 1]))
        u = usage.setdefault(info.key.diffuse, G.TexUsage())
        u.world_area += float(wa.sum())
        u.uv_area += float(uva.sum())
        pos_all.append(pos_rt)
        batches_src.append(dict(mat=mat_keys[key], pos=pos_rt, nrm=nrm_rt, uv=uv_gl, bones=bone_new, w=weights,
                                part=part_name if remap is not None else "",
                                levels=[tris] * 3 if simplify is not None else L.surfaces(mesh)))

    for m in ring_body.meshes(flver) if not batches_src else ():
        lib[m["name"]] = SimpleNamespace(image=m["image"])
        usage[m["name"]] = u = G.TexUsage()
        u.world_area, u.uv_area = 1.0, 1.0
        tex_names.append(m["name"])
        materials.append([m["name"], F.MAT_LIT, F.BLEND_OPAQUE, 0, m["name"], -1, m["gain"]])
        material_specular.append("")
        material_sources.append({"material": m["name"], "mtd": "", "diffuse_gain": m["gain"], "status": "ring body"})
        bones = np.vectorize(lambda o: new_of[int(o)])(m["bones"])
        pos_rt, nrm_rt = m["pos"] * coords.MIRROR, m["nrm"] * coords.MIRROR
        pos_all.append(pos_rt)
        batches_src.append(dict(mat=len(materials) - 1, pos=pos_rt, nrm=nrm_rt, uv=np.full((len(pos_rt), 2), 0.5), bones=bones,
                                w=m["w"], part="", levels=[m["tris"]] * 3))

    full_triangles = sum(len(src["levels"][0]) for src in batches_src)
    full_surface = L.choose(batches_src, detail)
    if skin_filter is not None:
        batches_src = skin_filter(batches_src)
        pos_all = [src["pos"][np.unique(np.concatenate([src["tris"], src["far"]]))] for src in batches_src]
    if not batches_src and not getattr(binders, "geometry_optional", False):
        raise ValueError(f"{model}: no drawable meshes")
    if pos_all:
        allpos = np.concatenate(pos_all)
        mn, mx = allpos.min(0), allpos.max(0)
    else:  # a clip-only file (weapon class pack without new weapon models): empty TEXT/MATL/SBAT/VDAT
        mn = mx = np.zeros(3)
    dq_offset = (mn + mx) / 2
    dq_scale = np.maximum((mx - mn) / 2 / 32767.0, 1e-5)

    far_triangles = sum(len(src["far"]) for src in batches_src)
    far_stray = L.stray(full_surface, L.corners(batches_src, lambda src: src["far"])) if far_triangles else 0.0
    if not L.pays(sum(len(src["tris"]) for src in batches_src), far_triangles, far_stray):
        far_triangles, far_stray, batches_src = 0, 0.0, [{**src, "far": L.NONE} for src in batches_src]
    spheres = L.bone_spheres(batches_src, len(bones_out)) if batches_src and detail != "full" else []

    vparts, iparts, batch_recs = [], [], []
    total_tris = 0
    for src in L.by_material(batches_src):
        for draw in L.draws(src):
            vidx, near, far = L.indices(draw["tris"], draw["far"], len(src["pos"]))
            pal = draw["pal"]
            slot = {bidx: k for k, bidx in enumerate(pal)}
            n = len(vidx)
            rec = np.zeros(n, dtype=[("pos", "<i2", 4), ("nrm", "i1", 4), ("bi", "u1", 4), ("bw", "u1", 4), ("uv", "<i2", 2)])
            assert rec.dtype.itemsize == F.SKINNED_STRIDE
            q = np.rint((src["pos"][vidx] - dq_offset) / dq_scale)
            rec["pos"][:, :3] = np.clip(q, -32767, 32767).astype(np.int16)
            rec["nrm"][:, :3] = np.clip(np.rint(src["nrm"][vidx] * 127), -127, 127).astype(np.int8)
            w = src["w"][vidx]
            bw = quantize_skin_weights(w)
            for k in range(4):
                bones_k = src["bones"][vidx, k]
                rec["bi"][:, k] = np.array([slot.get(int(bb), 0) * 3 for bb in bones_k], dtype=np.uint8)
                rec["bw"][:, k] = bw[:, k]
            uvv = src["uv"][vidx]
            uv_scale = G._uv_scale(uvv)
            rec["uv"] = np.clip(np.rint(uvv / uv_scale), -32767, 32767).astype(np.int16)
            vparts.append(rec.tobytes())
            iparts.append((near.astype("<u2").tobytes(), far.astype("<u2").tobytes()))
            batch_recs.append(dict(mat=src["mat"], pal=pal, vcount=n, icount=near.size, far=far.size, uv_scale=uv_scale))
            total_tris += len(near)

    voff = 0
    vdat = bytearray()
    for rec, data in zip(batch_recs, vparts):
        voff = F.align(voff, 16)
        vdat.extend(b"\0" * (voff - len(vdat)))
        rec["voff"] = voff
        vdat.extend(data)
        voff += len(data)
    vertex_bytes = F.align(len(vdat), 16)
    vdat.extend(b"\0" * (vertex_bytes - len(vdat)))
    for level, key in enumerate(("ioff", "far_off")):  # a level's indices lie together
        for rec, data in zip(batch_recs, iparts):
            off = F.align(len(vdat), 4)
            vdat.extend(b"\0" * (off - len(vdat)))
            rec[key] = off
            vdat.extend(data[level])
    vdat.extend(b"\0" * (F.align(len(vdat), 16) - len(vdat)))

    # --- textures -------------------------------------------------------------------------------
    # A derived diffuse + specular texture replaces its diffuse for every material with that pair: a
    # shared texture stays one texture (c3460's dull leather shares c3469_* and gets its dimmer specular too).
    for (diffuse, specular), name in specular_bases.items():
        lib[name] = SimpleNamespace(image=specular_base_colour(image(diffuse), image(specular)))
        usage[name] = usage[diffuse]
    if specular_bases:
        for m, specular in zip(materials, material_specular):
            m[0] = specular_bases.get((m[0], specular), m[0])
        tex_names = list(dict.fromkeys(m[0] for m in materials))
    tex_dir = out_dir
    jobs = []
    for name in tex_names:
        img = image(name)
        h, w_ = img.shape[:2]
        # Characters are seen from a few metres: 4x the map's texel density (still capped by the profile).
        px_per_uv = texel_scale * profile.diffuse_px_per_m * usage[name].metres_per_uv()
        tw, th = T.choose_size(w_, h, px_per_uv, F.TEX_DIFFUSE,
                               dataclasses.replace(profile, diffuse_min=max(profile.diffuse_min, min_texture_px)))
        if name in blended:
            img = T.dense_strands(img, tw, th)
        alpha = T.image_has_alpha(img)
        key = T.make_cache_key(None, name, tw, th, alpha, profile.mipmaps, profile.etc1_quality,
                               __import__("hashlib").blake2b(img.tobytes(), digest_size=8).hexdigest())
        jobs.append(T.TextureJob(name, F.TEX_DIFFUSE, tw, th, alpha, profile.mipmaps and min(tw, th) >= 16,
                                 profile.etc1_quality, img, key))
    tex_results = tex_conv.convert_all(jobs, tex_dir)
    tex_index = {r.name: i for i, r in enumerate(tex_results)}
    has_alpha = {r.name: r.has_alpha for r in tex_results}
    for m in materials:
        if m[2] == F.BLEND_ALPHATEST and not has_alpha.get(m[0], False):
            m[2] = F.BLEND_OPAQUE

    # --- animations -----------------------------------------------------------------------------
    by_id = {}
    for e in anibnd.entries:
        aid = _anim_id(e.name)
        if aid is not None and e.name.lower().endswith(".hkx"):
            by_id[aid] = e
    # TAE: the player's anibnd has one file per animation group (a00.tae, a23.tae: clip aXX_YYYY is
    # YYYY in aXX.tae); other characters have a single TAE with the full ids
    tae_entries = [e for e in anibnd.entries if e.name.lower().endswith(".tae")]
    group_taes = {}
    for e in tae_entries:
        mt = re.fullmatch(r"a(\d+)\.tae", e.name.replace("\\", "/").split("/")[-1].lower())
        if mt:
            group_taes[int(mt.group(1))] = e
    parsed_taes: dict = {}
    tae_error = ""

    def clip_events(aid: int) -> list:
        nonlocal tae_error
        # Explicit full-TAE import resolved by the assembly. An HKX-only import
        # does not change this mapping: its original events must remain intact.
        if binders:
            aid = getattr(binders, 'event_sources', {}).get(aid, aid)
        if group_taes and aid // 10000 in group_taes and len(tae_entries) > 1:
            key, local = aid // 10000, aid % 10000
            entry = group_taes[key]
        elif tae_entries:
            key, local, entry = "single", aid, tae_entries[0]
        else:
            return []
        if key not in parsed_taes:
            try:
                parsed_taes[key] = parse_tae_ds1(bytes(entry.data))
            except TaeError as ex:
                tae_error = str(ex)
                parsed_taes[key] = {}
        return parsed_taes[key].get(local, [])
    n_tracks = len(bones_out) if bind_pose_clip else len(hk_names)
    # A file has no more tracks than bones: the skeleton of an illusory wall (o4510) also animates its rubble, which
    # the mesh lacks. Only then the tracks without a bone are left out.
    kept = None
    if n_tracks > len(bones_out):
        kept = sorted({b["track"] for b in bones_out if b["track"] >= 0}) or [0]
        for b in bones_out:
            b["track"] = kept.index(b["track"]) if b["track"] >= 0 else -1
    stored_tracks = n_tracks if kept is None else len(kept)
    track_scale = [kept_scale[fl_index[hk_names[p]]] if p >= 0 and hk_names[p] in fl_index else np.ones(3) for p in hk_parent]
    ref_local = []
    for name in hk_names:
        r = hk_ref[name]
        ref_local.append((np.array(list(r.translation)) * track_scale[len(ref_local)], np.array([r.rotation.x, r.rotation.y, r.rotation.z, r.rotation.w])))
    root_tracks = [i for i, p in enumerate(hk_parent) if p < 0]
    anim_recs, key_blob, events = [], bytearray(), []
    if bind_pose_clip:
        t_all = np.array([b["t"] for b in bones_out], dtype=np.float64)
        q_all = np.array([b["q"] for b in bones_out], dtype=np.float64)
        q_all /= np.maximum(np.linalg.norm(q_all, axis=1, keepdims=True), 1e-9)
        tscale = max(float(np.abs(t_all).max()) / 32767.0, 1e-6)
        keys = np.zeros((1, n_tracks), dtype=[("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
        keys["q"][0] = np.clip(np.rint(q_all * 32767), -32767, 32767).astype(np.int16)
        keys["t"][0] = np.clip(np.rint(t_all / tscale), -32767, 32767).astype(np.int16)
        key_blob.extend(keys.tobytes())
        anim_recs.append(dict(id=0, frames=1, flags=F.ANIM_LOOPING, fps=30.0, duration=0.0, tscale=tscale, koff=0,
                              ev0=0, evn=0, name="bind_pose", motion=None))
    motion_cache = {}
    animation_sources = getattr(binders, 'animation_sources', {}) if binders else {}
    for aid in anim_ids:
        source_aid = animation_sources.get(aid, aid)
        e = by_id.get(source_aid)
        if e is None:
            continue
        if source_aid in motion_cache:
            record = dict(motion_cache[source_aid])
            evs = clip_events(aid)
            record.update(id=aid, ev0=len(events), evn=len(evs))
            anim_recs.append(record)
            events.extend(evs)
            continue
        an = e.to_binary_file(AnimationHKX)
        ac = an.animation_container
        ic = ac.to_interleaved_container() if not ac.is_interleaved else ac
        frames = ic.interleaved_data
        track_bones = ac.get_track_bone_indices()
        nf = len(frames)
        t_arr = np.zeros((nf, n_tracks, 3))
        q_arr = np.zeros((nf, n_tracks, 4))
        for k in range(n_tracks):
            t_arr[:, k], q_arr[:, k] = ref_local[k]
        for f_i, frame in enumerate(frames):
            for tr, trs in enumerate(frame):
                hb = track_bones[tr]
                if hb < 0 or hb >= n_tracks:
                    continue
                t_arr[f_i, hb] = np.array(list(trs.translation)) * track_scale[hb]
                q_arr[f_i, hb] = [trs.rotation.x, trs.rotation.y, trs.rotation.z, trs.rotation.w]
        flags = F.ANIM_LOOPING | F.ANIM_ROOT_LOCKED
        for rt in root_tracks:  # play in place
            t_arr[:, rt, 0] = t_arr[0, rt, 0]
            t_arr[:, rt, 2] = t_arr[0, rt, 2]
        t_arr[..., 2] *= -1.0                   # mirror translation
        q_arr[..., 0] *= -1.0                   # mirror rotation: (-x, -y, z, w)
        q_arr[..., 1] *= -1.0
        q_arr /= np.maximum(np.linalg.norm(q_arr, axis=2, keepdims=True), 1e-9)
        # keep quaternion signs continuous for interpolation
        for f_i in range(1, nf):
            flip = (q_arr[f_i] * q_arr[f_i - 1]).sum(1) < 0
            q_arr[f_i, flip] *= -1
        if kept is not None:
            t_arr, q_arr = t_arr[:, kept], q_arr[:, kept]
        tmax = float(np.abs(t_arr).max()) if t_arr.size else 1.0
        tscale = max(tmax / 32767.0, 1e-6)
        keys = np.zeros((nf, t_arr.shape[1]), dtype=[("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
        keys["q"] = np.clip(np.rint(q_arr * 32767), -32767, 32767).astype(np.int16)
        keys["t"] = np.clip(np.rint(t_arr / tscale), -32767, 32767).astype(np.int16)
        duration = float(getattr(ac.hkx_animation, "duration", 0.0) or (nf - 1) / 30.0)
        fps = (nf - 1) / duration if duration > 0 else 30.0
        off = len(key_blob)
        key_blob.extend(keys.tobytes())
        evs = clip_events(aid)
        anim_recs.append(dict(id=aid, frames=nf, flags=flags, fps=fps, duration=duration, tscale=tscale, koff=off,
                              ev0=len(events), evn=len(evs), name=e.name.replace("\\", "/").split("/")[-1][:15],
                              motion=_root_motion(ac)))
        events.extend(evs)
        motion_cache[source_aid] = dict(anim_recs[-1])

    # --- write ----------------------------------------------------------------------------------
    radius = float(np.linalg.norm(np.maximum(np.abs(mn), np.abs(mx)))) * 1.5 + 0.5
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_WEARABLE_VERSION if any(m[5] >= 32 for m in materials) else F.CHAR_VERSION)
    w.add_section("INFO", F.CHAR_INFO.pack(F.fixed_str(model, 8), len(bones_out), stored_tracks, *mn, *mx,
                                           *dq_scale, *dq_offset, radius, vertex_bytes, 0, 0, 0, 0), 1)
    w.add_section("BONE", b"".join(F.CHAR_BONE.pack(b["parent"], b["track"], *b["inv_bind"].reshape(-1), *b["t"],
                                                    *b["q"], F.fixed_str(b["name"], 24)) for b in bones_out), len(bones_out))
    w.add_section("TEXT", b"".join(F.TEXTURE_ENTRY.pack(F.fixed_str(t.file, 32), t.width, t.height, t.gpu_format,
                                                        t.mip_levels, F.TEX_HAS_ALPHA if t.has_alpha else 0, t.kind,
                                                        t.gpu_bytes, 0) for t in tex_results), len(tex_results))
    # Material.reserved = 1 + display-mask bit (0 = always drawn)
    w.add_section("MATL", b"".join(F.MATERIAL.pack(tex_index[m[0]], F.NO_TEXTURE, F.NO_TEXTURE, m[1], m[2], m[3],
                                                   F.PASS_OPAQUE, m[5] + 1, m[6], F.fixed_str(m[4], 32))
                                   for m in materials), len(materials))
    w.add_section("SBAT", b"".join(F.SKIN_BATCH.pack(r["mat"], len(r["pal"]), r["voff"], r["vcount"], r["ioff"],
                                                     r["icount"], r["uv_scale"],
                                                     *(r["pal"] + [0] * (F.MAX_PALETTE - len(r["pal"]))))
                                   for r in batch_recs), len(batch_recs))
    if far_triangles:
        w.add_section("LOD1", b"".join(F.CHAR_LEVEL.pack(r["far_off"], r["far"], far_stray) for r in batch_recs), len(batch_recs))
    if spheres:
        w.add_section("BSP1", b"".join(F.CHAR_BONE_SPHERE.pack(*sphere) for sphere in spheres), len(spheres))
    w.add_section("VDAT", bytes(vdat), 1)
    w.add_section("ANIM", b"".join(F.CHAR_ANIM.pack(a["id"], a["frames"], a["flags"], a["fps"], a["duration"],
                                                    a["tscale"], a["koff"], a["ev0"], a["evn"],
                                                    F.fixed_str(a["name"], 16)) for a in anim_recs), len(anim_recs))
    w.add_section("KEYS", bytes(key_blob), len(key_blob) // F.ANIM_KEY.size)
    rm_index, rm_samples = [], []
    for a in anim_recs:
        m = a["motion"]
        rm_index.append((len(rm_samples), len(m)) if m is not None else (0, 0))
        if m is not None:
            rm_samples.extend(m.tolist())
    if rm_samples:  # optional sections: the bones play in place, the extracted motion is kept here
        w.add_section("RMIX", b"".join(F.CHAR_ROOT_MOTION.pack(f, n) for f, n in rm_index), len(rm_index))
        w.add_section("RMOT", np.asarray(rm_samples, "<f4").tobytes(), len(rm_samples))
    if obj_action is not None:
        w.add_section("OACT", F.CHAR_OBJ_ACTION.pack(*obj_action), 1)
    if hit_volumes:  # optional: blades of held weapons, runtime model space of the bind pose (skinned like vertices)
        w.add_section("HITV", b"".join(F.CHAR_HIT_VOLUME.pack(bone, flags, *a, *b, r, F.fixed_str(nm, 16))
                                       for bone, flags, a, b, r, nm in hit_volumes), len(hit_volumes))
    for fcc in ("CMB1", "DMY1", "ATK1", "BDV1"):  # optional combat data (see combat_data.py)
        if fcc in combat_secs:
            w.add_section(fcc, *combat_secs[fcc])
    w.add_section("EVNT", b"".join(F.TAE_EVENT.pack(ev.type & 0xFFFFFFFF, ev.start, ev.end, len(ev.params), 0,
                                                    ev.params[:16].ljust(16, b"\0")) for ev in events), len(events))
    # CharInstance.reserved = NpcParam modelDispMask | 0x80000000 when known (0 = draw every part)
    w.add_section("INST", b"".join(F.CHAR_INSTANCE.pack(F.fixed_str(nm, 32), *pos, yaw, *dg, eid,
                                                        (mask | 0x80000000) if mask is not None else 0)
                                   for nm, pos, yaw, dg, eid, mask in instances), len(instances))
    from .sound import bind_sound_dummies
    data, sound_dummy_stats = bind_sound_dummies(w.build(), flver, getattr(binders, "extra_dummy_refs", ()))
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / f"{model}.dsa").write_bytes(data)
    tae = {k: v for p in parsed_taes.values() for k, v in p.items()}
    ev_types: dict[int, int] = {}
    for evs in tae.values():
        for ev in evs:
            ev_types[ev.type] = ev_types.get(ev.type, 0) + 1
    res.stats = {
        "model": model, "bones": len(bones_out), "animated_bones": stored_tracks, "triangles": total_tris,
        "full_triangles": full_triangles, "far_triangles": far_triangles, "far_stray_mm": round(far_stray * 1000, 1),
        "vertices": sum(r["vcount"] for r in batch_recs), "batches": len(batch_recs),
        "max_palette": max((len(r["pal"]) for r in batch_recs), default=0), "materials": len(materials),
        "textures": [{"name": t.name, "size": [t.width, t.height], "gpu_bytes": t.gpu_bytes} for t in tex_results],
        "animations": [{"id": a["id"], "frames": a["frames"], "duration": round(a["duration"], 3),
                        "events": a["evn"]} for a in anim_recs],
        "missing_animations": [a for a in anim_ids if animation_sources.get(a,a) not in by_id],
        "available_animations": len(by_id), "tae_animations": len(tae), "tae_error": tae_error,
        "tae_event_types": dict(sorted(ev_types.items())), "instances": len(instances),
        "skipped_meshes": skipped, "file_bytes": len(data), "key_bytes": len(key_blob),
        "extra_texture_binders": extra_sources,
        "source_materials": material_sources,
        "hit_volumes": [{"part": nm, "bone": bone, "length": round(float(np.linalg.norm(b - a)), 3)}
                        for bone, _f, a, b, _r, nm in hit_volumes],
    }
    if combat_stats is not None:
        res.stats["combat"] = combat_stats
    if specular_bases:
        res.stats["specular_base_textures"] = [{"name": n, "diffuse": d, "specular": s}
                                               for (d, s), n in specular_bases.items()]
    res.stats['sound_dummies'] = sound_dummy_stats
    return res
