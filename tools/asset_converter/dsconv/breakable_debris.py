"""Debris models of the breakable props and the per-map debris pack.

Every breakable object model `oNNNN` has a broken variant `oNNNN_1` in its objbnd: a FLVER whose rigid
pieces are bones named like the rigid bodies of `oNNNN_1.hkx` (one body per piece, e.g. o8410_22), and
that physics file. `export_debris` converts the variant into a static character model (DSA) with one
one-frame bind-pose clip (the runtime loader rejects `anim_count == 0`), its textures (.t3x) and a piece
table (bone, fixed, bounding sphere, mass). The converter never invents a piece: a rigid body without a
bone of its name, or a bone without a body, is an error unless the caller collects it
(`unmatched`), and the report lists it.

Pieces
  bone    index of the piece's bone in the DSA bone order (the DSA stores bones parents first)
  fixed   1 when the body's motion type is FIXED (hkMotionType 5), else 0
  centre  centre of the bounding box of the body's shape points, object space, runtime basis (z mirrored)
  radius  largest distance from that centre to a shape point (metres)
  mass    1 / inertiaAndMassInv.w (kg); 0 for a fixed body

Simplification: `export_debris` reduces every mesh with geometry.simplify_mesh at the profile's
simplify_error_m / simplify_min_ratio (borders free: pieces separate on the break frame, so cracks never show at rest); unreferenced vertices drop out
when the batches are built; bones, weights and the piece table are unchanged.
Static remnants: triangles whose vertices weigh mostly on bodiless bones stay at the bind pose; debris.json lists
`static_bones` and `static_triangles` per model.

Pack (`debris.pack`, one per map, referenced by DebrisModel.pack_offset / pack_bytes / texture_count)
Each model's block, 16-byte aligned, in this order:
  1. header: u32 dsa_bytes, u32 texture_bytes[texture_count], zero-padded to 16 bytes;
  2. the DSA (dsa_bytes), then zero padding to 16 bytes;
  3. each .t3x in DSA texture order (TEXT section order), each followed by zero padding to 16 bytes.
`pack_offset` is the block start in the pack (a multiple of 16), `pack_bytes` the whole block including
the final padding, so the next block starts at pack_offset + pack_bytes. The runtime reads one block into
one heap buffer and splits it with the header.

CLI (outputs go under --out, e.g. out/breakables-20261210/<map>/breakables/):
  python -m dsconv.breakable_debris --game-dir <game> --map m10_01_00_00 --out <dir> --tex3ds <tex3ds> --cache <dir>
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path
from typing import NamedTuple

import numpy as np

from . import coords
from . import formats as F
from .gamedir import map_file

HK_MOTION_FIXED = 5
MAX_PIECES_PER_MODEL = 96     # DebrisPool capacity (pieces per pile)


class DebrisError(ValueError):
    pass


class Piece(NamedTuple):
    bone: int
    fixed: int
    centre: tuple
    radius: float
    mass: float


class DebrisMatch(NamedTuple):
    """Result of matching rigid bodies to bones: unmatched bodies and bones are reported, never dropped silently."""
    pieces: list
    bodies_without_bone: list
    bones_without_body: list


def piece_rows(pieces) -> list:
    """Rows for formats.pack_breakables: (bone, fixed, reserved, centre, radius, mass)."""
    return [(p.bone, p.fixed, 0, tuple(p.centre), p.radius, p.mass) for p in pieces]


def shape_points(shape) -> np.ndarray:
    """Points of a body's shape in the body frame. object_collision.shape_triangles plus hkpConvexTransformShape
    (hkQsTransform: scale, rotation, translation of its child), which breakable `_1` physics uses (o2432)."""
    from .character import quat_to_matrix
    from .object_collision import shape_triangles
    name = type(shape).__name__
    if name == "hkpConvexTransformShape":
        t = shape.transform
        child = shape_points(shape.childShape)
        r = quat_to_matrix([float(t.rotation.x), float(t.rotation.y), float(t.rotation.z), float(t.rotation.w)])
        scale = np.array([float(v) for v in t.scale][:3])
        return (child * scale) @ r.T + np.array([float(v) for v in t.translation][:3])
    if name == "hkpSingleShapeContainer":
        return shape_points(shape.childShape)
    if name == "hkpListShape":
        return np.concatenate([shape_points(ci.shape) for ci in shape.childInfo])
    return np.concatenate([v for v, _f, _c in shape_triangles(shape)])


def body_pieces(hkx_bytes: bytes) -> list:
    """(name, fixed, centre, radius, mass) for every rigid body of a `_1.hkx`, in file order."""
    from soulstruct.havok.core import HKX
    from .object_collision import UnsupportedShape, _hk_transform
    data = HKX.from_bytes(hkx_bytes).root.namedVariants[0].variant
    out = []
    for system in data.systems:
        for body in system.rigidBodies:
            rot, pos = _hk_transform(body.motion.motionState.transform)
            try:
                local = shape_points(body.collidable.shape)
            except UnsupportedShape as ex:
                raise DebrisError(f"body {body.name}: unsupported shape {ex}") from ex
            pts = (local @ rot.T + pos) * coords.MIRROR
            lo, hi = pts.min(axis=0), pts.max(axis=0)
            centre = (lo + hi) / 2
            radius = float(np.linalg.norm(pts - centre, axis=1).max())
            inv_mass = float(body.motion.inertiaAndMassInv[3])
            fixed = int(body.motion.type) == HK_MOTION_FIXED
            mass = 0.0 if fixed or inv_mass <= 0 else 1.0 / inv_mass
            out.append((str(body.name), int(fixed), tuple(float(c) for c in centre), radius, mass))
    return out


def dsa_bone_names(dsa: bytes) -> list:
    c = F.read_character(dsa)
    return [b[-1].split(b"\0", 1)[0].decode("ascii", "replace") for b in c.section("BONE", F.CHAR_BONE)]


def match_names(bone_names: list, bodies: list) -> DebrisMatch:
    """Pieces by rigid-body name = bone name. Bodies whose name is no bone and bones no body names are listed."""
    index = {n: i for i, n in enumerate(bone_names)}
    pieces, orphans, seen = [], [], set()
    for name, fixed, centre, radius, mass in bodies:
        if name not in index:
            orphans.append(name)
            continue
        seen.add(name)
        pieces.append(Piece(index[name], fixed, centre, radius, mass))
    return DebrisMatch(pieces, orphans, [n for n in bone_names if n not in seen])


def match_pieces(dsa: bytes, hkx_bytes: bytes) -> DebrisMatch:
    return match_names(dsa_bone_names(dsa), body_pieces(hkx_bytes))


def static_report(dsa: bytes, bodiless: list) -> dict:
    """Visible geometry that stays at the bind pose: bones without a rigid body and the triangles whose
    three vertices weigh on average more than 0.5 on those bones (they never move; no piece is emitted)."""
    c = F.read_character(dsa)
    names = dsa_bone_names(dsa)
    static = {i for i, n in enumerate(names) if n in set(bodiless)}
    vdat, _ = c.section("VDAT")
    vtype = np.dtype([("pos", "<i2", 4), ("nrm", "i1", 4), ("bi", "u1", 4), ("bw", "u1", 4), ("uv", "<i2", 2)])
    tris = total = verts = 0
    for b in c.section("SBAT", F.SKIN_BATCH):
        npal, voff, vcount, ioff, icount = b[1:6]
        pal = np.array(b[7:7 + npal], dtype=np.int64)
        v = np.frombuffer(vdat, vtype, vcount, voff)
        is_static = np.isin(pal[v["bi"] // 3], list(static))             # (vcount, 4)
        share = (is_static * (v["bw"] / 255.0)).sum(1)                   # weight on bodiless bones
        idx = np.frombuffer(vdat, "<u2", icount, ioff).reshape(-1, 3)
        tris += int((share[idx].mean(1) > 0.5).sum())
        total += len(idx)
        verts += vcount
    return {"static_bones": sorted(static), "static_triangles": tris, "triangles": total, "vertices": verts}


def map_texture_source(game_dir: Path, map_id: str):
    """texture_source(name) -> DDS bytes or None over the map's texture library."""
    from . import textures as T
    from .gamedir import detect_game, find_map_sources
    sources = find_map_sources(detect_game(Path(game_dir)), map_id)
    lib = T.TextureLibrary()
    for path in sources.tpf_binders:
        lib.add_binder(path)
    for path in sources.loose_tpfs:
        lib.add_loose_tpf(path)

    def texture(name):
        s = lib.get(name)
        return s.loader() if s else None
    return texture


def export_debris(obj_dir: Path, model: str, out_dir: Path, *, tex_conv, texture_source=None, profile=None,
                  unmatched: dict | None = None, simplify: bool = True, lock_border: bool = False):
    """Convert `<model>_1` of obj/<model>.objbnd.dcx. Returns (dsa_bytes, textures, pieces): textures are the
    .t3x files in DSA texture order, pieces a list of Piece. `unmatched` (optional dict) receives
    {"bodies_without_bone": [...], "bones_without_body": [...]}; without it a body without a bone raises.
    `simplify`: reduce each mesh at the profile's simplify_error_m / simplify_min_ratio (borders free);
    `unmatched` also receives the `static_report`. Files are written to out_dir (<model>_1.dsa and the .t3x files): give each model its own directory."""
    from . import animated_objects as AO
    from . import character as C
    from .profiles import PROFILES
    obj_dir, out_dir = Path(obj_dir), Path(out_dir)
    binders = AO.load_debris_binders(obj_dir, model)
    binders.game_root = obj_dir.parent
    name = f"{model}_1"
    profile = profile or PROFILES["low"]
    C.convert_character(None, name, [], out_dir, tex_conv, profile, (), binders=binders,
                        texture_source=texture_source, texel_scale=1.0, bind_pose_clip=True,
                        simplify=(profile.simplify_error_m, profile.simplify_min_ratio, lock_border) if simplify else None)
    dsa = (out_dir / f"{name}.dsa").read_bytes()
    match = match_pieces(dsa, binders.broken_hkx)
    if unmatched is not None:
        unmatched["bodies_without_bone"] = match.bodies_without_bone
        unmatched["bones_without_body"] = match.bones_without_body
        unmatched["static"] = static_report(dsa, match.bones_without_body)
    elif match.bodies_without_bone:
        raise DebrisError(f"{model}: rigid bodies without a bone: {match.bodies_without_bone}")
    if not match.pieces or len(match.pieces) > MAX_PIECES_PER_MODEL:
        raise DebrisError(f"{model}: {len(match.pieces)} pieces (1..{MAX_PIECES_PER_MODEL} allowed)")
    textures = []
    for row in F.read_character(dsa).section("TEXT", F.TEXTURE_ENTRY):
        stem = row[0].split(b"\0", 1)[0].decode("ascii")
        textures.append((out_dir / f"{stem}.t3x").read_bytes())
    return dsa, textures, match.pieces


def _pad16(buf: bytearray) -> None:
    buf.extend(b"\0" * (F.align(len(buf), 16) - len(buf)))


def block_bytes(dsa: bytes, textures: list) -> bytes:
    """One model's pack block (module docstring)."""
    block = bytearray(struct.pack(f"<{1 + len(textures)}I", len(dsa), *(len(t) for t in textures)))
    _pad16(block)
    block += dsa
    _pad16(block)
    for t in textures:
        block += t
        _pad16(block)
    return bytes(block)


def split_block(block: bytes, texture_count: int) -> tuple:
    """(dsa, [t3x...]) of a block with `texture_count` textures, as the runtime splits it."""
    head = struct.unpack_from(f"<{1 + texture_count}I", block)
    off = F.align(4 * (1 + texture_count), 16)
    dsa = block[off:off + head[0]]
    off += F.align(head[0], 16)
    out = []
    for n in head[1:]:
        out.append(block[off:off + n])
        off += F.align(n, 16)
    return dsa, out


def write_pack(models) -> tuple:
    """models: [(model number, dsa bytes, [t3x bytes], [Piece])] -> (pack bytes, [DebrisModel rows]).
    A row is (model, piece_count, first_piece, pack_offset, pack_bytes, texture_count), the shape that
    formats.pack_breakables takes; first_piece counts pieces over the models in order."""
    pack = bytearray()
    rows, first = [], 0
    for model, dsa, textures, pieces in models:
        block = block_bytes(dsa, textures)
        rows.append((int(model), len(pieces), first, len(pack), len(block), len(textures)))
        pack += block
        first += len(pieces)
    return bytes(pack), rows


def breakable_models(entries) -> list:
    """Sorted distinct model numbers of a breakable table."""
    return sorted({e.model for e in entries})


def export_models(entries, game_dir: Path, map_id: str, out_dir: Path, tex_conv, profile=None) -> tuple:
    """Export the debris of every breakable model of `entries` into out_dir (one folder per model).
    Returns (report dict, exported) where exported is [(model number, dsa, [t3x], [Piece])] in model order;
    a model that cannot be exported is listed in report["models"] with debris False and its reason."""
    game_dir = Path(game_dir)
    obj_dir = game_dir / "obj"
    texture = map_texture_source(game_dir, map_id)
    out_dir.mkdir(parents=True, exist_ok=True)
    exported, report = [], {"map": map_id, "models": {}}
    for number in breakable_models(entries):
        model = f"o{number:04d}"
        info = {}
        report["models"][model] = info
        try:
            if not (obj_dir / f"{model}.objbnd.dcx").exists():
                raise DebrisError("no objbnd")
            unmatched = {}
            dsa, tex, pieces = export_debris(obj_dir, model, out_dir / model, tex_conv=tex_conv,
                                             texture_source=texture, profile=profile, unmatched=unmatched)
        except (DebrisError, ValueError) as ex:
            info["debris"] = False
            info["reason"] = str(ex)
            continue
        info.update(debris=True, pieces=len(pieces), fixed=sum(p.fixed for p in pieces), textures=len(tex),
                    dsa_bytes=len(dsa), texture_bytes=sum(len(t) for t in tex),
                    block_bytes=len(block_bytes(dsa, tex)), **{k: v for k, v in unmatched.items() if k != "static"},
                    **unmatched["static"])
        exported.append((number, dsa, tex, pieces))
    return report, exported


def build_map(game_dir: Path, map_id: str, out_dir: Path, tex_conv, profile=None) -> dict:
    """Export the debris of every breakable model of one map into out_dir (per-model folders, debris.pack,
    debris.json). Returns the report dict."""
    from soulstruct.darksouls1r.maps import MSB
    from . import breakables as B
    from .gameparam import scan_gameparam
    game_dir = Path(game_dir)
    msb = MSB.from_path(game_dir / map_file(map_id))
    params = scan_gameparam(game_dir)[0]["ObjectParam"].rows
    entries = B.breakable_table(msb, params, B.map_number(map_id), obj_dir=game_dir / "obj")
    report, exported = export_models(entries, game_dir, map_id, out_dir, tex_conv, profile)
    pack, rows = write_pack(exported)
    (out_dir / "debris.pack").write_bytes(pack)
    all_pieces = [p for _n, _d, _t, ps in exported for p in ps]
    report.update(pack_bytes=len(pack), model_rows=[list(r) for r in rows], piece_count=len(all_pieces),
                  max_pieces=max((r[1] for r in rows), default=0))
    (out_dir / "debris.json").write_text(json.dumps(report, indent=1) + "\n")
    return report


def main() -> None:
    from . import textures as T
    p = argparse.ArgumentParser()
    p.add_argument("--game-dir", type=Path, required=True)
    p.add_argument("--map", required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--tex3ds", type=Path, required=True)
    p.add_argument("--cache", type=Path, required=True)
    a = p.parse_args()
    report = build_map(a.game_dir, a.map, a.out, T.Tex3dsConverter(a.tex3ds, a.cache / "textures", 4))
    print(json.dumps({k: v for k, v in report.items() if k != "models"}, indent=1))


if __name__ == "__main__":
    main()
