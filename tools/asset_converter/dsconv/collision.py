"""Map collision (HKX via soulstruct-havok) and navmesh (NVM) conversion.

Collision is kept separate from render geometry: it is never simplified, it carries the original
surface material per triangle, and each MSB collision part keeps its display groups (the original
draw-group visibility system) and environment-light id.
"""
from __future__ import annotations

import logging
import struct
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from . import coords
from . import formats as F

_LOG = logging.getLogger(__name__)
WALKABLE_COS = 0.643  # cos(50 deg)


def source_filter_flags(hit_filter: int) -> int:
    if not 0 <= hit_filter <= 255:
        raise ValueError('MSB hit filter does not fit DSC2')
    flags = F.COLL_PART_SOURCE_FILTER | (hit_filter << F.COLL_PART_FILTER_SHIFT)
    return flags | F.COLL_PART_ZONE_ONLY if hit_filter == F.ZONE_ONLY_FILTER else flags


def mark_zone_only(collision: bytes) -> bytes:
    """Sets COLL_PART_ZONE_ONLY on every filter-17 part of a collision.dsc written before the flag existed
    (every other byte unchanged, CRC refreshed). Idempotent; DSC1 files have no filters and are returned as is."""
    from .collision_roles import update_crc
    c = F.read_collision(collision)
    if c.version < 2:
        return collision
    off, _, _ = c.sections["CPRT"]
    out = bytearray(collision)
    for i, row in enumerate(c.section("CPRT", F.COLL_PART)):
        flags = row[-1]
        if (flags & F.COLL_PART_SOURCE_FILTER and not flags & F.COLL_PART_OBJECT
                and (flags >> F.COLL_PART_FILTER_SHIFT) & 0xFF == F.ZONE_ONLY_FILTER):
            struct.pack_into("<I", out, off + i * F.COLL_PART.size + F.COLL_PART.size - 4,
                             flags | F.COLL_PART_ZONE_ONLY)
    update_crc(out)
    return bytes(out)


def bitset_words(bitset, words: int = 4) -> list[int]:
    out = [0] * words
    for bit in getattr(bitset, "enabled_bits", ()) or ():
        if 0 <= bit < words * 32:
            out[bit // 32] |= 1 << (bit % 32)
    return out


@dataclass
class CollisionPart:
    name: str
    display_groups: list[int]
    navmesh_groups: list[int]
    env_id: int | None
    aabb_min: np.ndarray
    aabb_max: np.ndarray
    flags: int = 0  # F.COLL_PART_OBJECT / F.COLL_PART_DOOR


@dataclass
class CollisionData:
    vertices: np.ndarray = field(default_factory=lambda: np.zeros((0, 3), np.float32))
    triangles: np.ndarray = field(default_factory=lambda: np.zeros((0, 3), np.uint32))
    tri_part: np.ndarray = field(default_factory=lambda: np.zeros(0, np.uint16))
    tri_material: np.ndarray = field(default_factory=lambda: np.zeros(0, np.uint8))
    tri_flags: np.ndarray = field(default_factory=lambda: np.zeros(0, np.uint8))
    parts: list[CollisionPart] = field(default_factory=list)
    nav_vertices: np.ndarray = field(default_factory=lambda: np.zeros((0, 3), np.float32))
    nav_triangles: list[tuple] = field(default_factory=list)
    missing_models: list[str] = field(default_factory=list)
    grid_cell: float = 4.0

    @property
    def bounds(self) -> tuple[np.ndarray, np.ndarray]:
        if len(self.vertices) == 0:
            return np.zeros(3), np.zeros(3)
        return self.vertices.min(0), self.vertices.max(0)


def _body_transform(entry) -> tuple[np.ndarray, np.ndarray] | None:
    """Rotation and translation of the model's rigid body; None when it sits at the origin."""
    from soulstruct.havok.core import HKX
    from soulstruct.havok.fromsoft.shared.map_collision import MapCollisionModel
    from .object_collision import _hk_transform

    _, system = MapCollisionModel.get_hkx_physics(entry.to_binary_file(HKX))
    rot, pos = _hk_transform(system.rigidBodies[0].motion.motionState.transform)
    if np.allclose(rot, np.eye(3), atol=1e-6) and np.allclose(pos, 0, atol=1e-6):
        return None
    return rot, pos


def _model_meshes(entry) -> list[tuple[np.ndarray, np.ndarray, int]]:
    """(vertices, faces, material index) of a map collision model. The one model that is a bare convex shape
    instead of a mesh (m13_02 h9200B2) becomes its hull; it carries no material, so 0. Its faces wind inwards
    here like the game's own meshes: the mirrored runtime space turns them outwards."""
    from soulstruct.havok.core import HKX
    from soulstruct.havok.fromsoft.shared.map_collision import MapCollisionModel
    from .object_collision import _orient_outwards, shape_triangles

    _, system = MapCollisionModel.get_hkx_physics(entry.to_binary_file(HKX))
    shape = system.rigidBodies[0].collidable.shape
    if shape.get_type_name() == "hkpMoppBvTreeShape":
        return [(np.asarray(m.vertices)[:, :3], np.asarray(m.faces)[:, :3], m.material_index)
                for m in entry.to_binary_file(MapCollisionModel).meshes]
    return [(v, _orient_outwards(v, f)[:, ::-1] if convex else f, 0) for v, f, convex in shape_triangles(shape)]


def load_collision(msb, hkx_bhd: Path | None, *, source_bank: str | None = None,
                   part_names: frozenset[str] | None = None, body_transforms: bool = False) -> CollisionData:
    """Load complete original meshes, preserving the logical MSB part names.

    MSB models use h-prefixed identities even when selecting their l-bank map
    physics resources. Existing callers retain their exact original behavior.
    A caller selecting another bank must provide that original binder explicitly.
    The game moves characters on the l bank only: the player's collision layer meets layers 27/28 (l resources)
    and not 26 (h resources), DarkSoulsRemastered.exe 0x3E29A0, 0x3E8670 and the layer matrix 0x29D990.

    body_transforms: also apply the rigid body's own transform, as the game does (the MSB matrix is
    multiplied by the source body's, DarkSoulsRemastered.exe 0x2A9D10). Off by default: Undead Burg's
    h1120B1 is the only affected model of the hand-tuned maps and their output stays as it was.
    """
    from soulstruct.havok.fromsoft.shared.hkx_binder import HKXBHD

    if source_bank not in (None, 'h', 'l'):
        raise ValueError('collision source_bank must be h, l, or None')
    data = CollisionData()
    if hkx_bhd is None:
        return data
    binder = HKXBHD.from_path(hkx_bhd)
    by_model = {}
    for entry in binder.entries:
        stem = entry.name.replace("\\", "/").split("/")[-1].split(".")[0]  # h0000B1A18
        by_model[stem[:7]] = entry
    loaded = {}
    verts, tris, tri_part, tri_mat = [], [], [], []
    vbase = 0
    for part in msb.collisions:
        if part_names is not None and part.name not in part_names:
            continue
        model = part.model.name if part.model else part.name
        lookup_model = source_bank + model[1:] if source_bank is not None else model
        entry = by_model.get(lookup_model)
        if entry is None:
            data.missing_models.append(model)
            continue
        if model not in loaded:
            loaded[model] = (_model_meshes(entry),
                             _body_transform(entry) if body_transforms else None)
        meshes, body = loaded[model]
        lin, trans = coords.msb_matrix(part.translate, part.rotate, getattr(part, "scale", (1, 1, 1)))
        part_index = len(data.parts)
        pmin, pmax = np.full(3, np.inf), np.full(3, -np.inf)
        for v, f, material in meshes:
            if body is not None:
                v = v @ body[0].T + body[1]
            v = coords.to_runtime_points(v, lin, trans).astype(np.float32)
            f = f.astype(np.uint32)
            if len(f) == 0:
                continue
            verts.append(v)
            tris.append(f + vbase)
            tri_part.append(np.full(len(f), part_index, np.uint16))
            tri_mat.append(np.full(len(f), material & 0xFF, np.uint8))
            vbase += len(v)
            pmin, pmax = np.minimum(pmin, v.min(0)), np.maximum(pmax, v.max(0))
        env = getattr(part, "environment_event", None)
        data.parts.append(CollisionPart(
            part.name, bitset_words(part.display_groups), bitset_words(getattr(part, "navmesh_groups", None)),
            int(env.entity_id) if env is not None else None,
            pmin if np.isfinite(pmin).all() else np.zeros(3), pmax if np.isfinite(pmax).all() else np.zeros(3),
            source_filter_flags(int(part.hit_filter_id))))
    if verts:
        data.vertices = np.concatenate(verts)
        data.triangles = np.concatenate(tris)
        data.tri_part = np.concatenate(tri_part)
        data.tri_material = np.concatenate(tri_mat)
        a, b, c = (data.vertices[data.triangles[:, i]] for i in range(3))
        n = np.cross(b - a, c - a)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        data.tri_flags = (n[:, 1] >= WALKABLE_COS).astype(np.uint8)
    return data


def add_object_parts(data: CollisionData, objects) -> dict:
    """Appends object collision (object_collision.ObjectCollision) as parts after the map's own.
    Each object gets its own vertices (never shared with another part: the runtime can move a part's
    vertices out of the world to switch it off). No draw groups, no navmesh groups, default light."""
    if not objects:
        return {"parts": 0, "doors": 0, "triangles": 0}
    if len(data.parts) + len(objects) > 0xFFFF:
        raise ValueError("too many collision parts")
    verts, tris, part, mat = [data.vertices], [data.triangles], [data.tri_part], [data.tri_material]
    flags = [data.tri_flags]
    vbase = len(data.vertices)
    doors = 0
    for obj in objects:
        index = len(data.parts)
        v = obj.vertices.astype(np.float32)
        f = obj.faces.astype(np.uint32)
        a, b, c = (v[f[:, i]].astype(np.float64) for i in range(3))
        n = np.cross(b - a, c - a)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        verts.append(v)
        tris.append(f + vbase)
        part.append(np.full(len(f), index, np.uint16))
        mat.append(np.zeros(len(f), np.uint8))
        flags.append((n[:, 1] >= WALKABLE_COS).astype(np.uint8))
        vbase += len(v)
        data.parts.append(CollisionPart(obj.name, [0] * 4, [0] * 4, None, v.min(0), v.max(0), obj.flags))
        doors += bool(obj.flags & F.COLL_PART_DOOR)
    data.vertices = np.concatenate(verts)
    data.triangles = np.concatenate(tris)
    data.tri_part = np.concatenate(part)
    data.tri_material = np.concatenate(mat)
    data.tri_flags = np.concatenate(flags)
    return {"parts": len(objects), "doors": doors, "triangles": int(sum(len(o.faces) for o in objects))}


def load_navmesh(msb, nvmbnd: Path | None, data: CollisionData):
    if nvmbnd is None:
        return
    from soulstruct.base.maps.navmesh.nvm import NVM
    from soulstruct.darksouls1r.maps.navmesh.nvmbnd import NVMBND

    binder = NVMBND.from_path(nvmbnd)
    entries = {e.name.replace("\\", "/").split("/")[-1].split(".")[0][:7]: e for e in binder.entries}
    verts, tris = [], []
    base = 0
    for index, part in enumerate(msb.navmeshes):
        model = part.model.name if part.model else part.name
        entry = entries.get(model)
        if entry is None:
            continue
        nvm = NVM.from_bytes(entry.data)
        lin, trans = coords.msb_matrix(part.translate, part.rotate)
        v = np.asarray(nvm.vertices, dtype=np.float64).reshape(-1, 3)
        verts.append(coords.to_runtime_points(v, lin, trans).astype(np.float32))
        tri_base = len(tris)
        for t in nvm.triangles:
            adj = tuple((c + tri_base) if c >= 0 else -1 for c in t.connected_indices)
            tris.append((tuple(i + base for i in t.vertex_indices), adj, t.flags & 0xFFFF, index))
        base += len(v)
    if verts:
        data.nav_vertices = np.concatenate(verts)
        data.nav_triangles = tris


def build_grid(data: CollisionData) -> tuple[np.ndarray, float, int, int, np.ndarray, np.ndarray]:
    """Uniform XZ grid; every triangle is listed in each cell its XZ bounds overlap (CSR arrays)."""
    lo, hi = data.bounds
    cell = data.grid_cell
    origin = np.array([lo[0], lo[2]])
    nx = max(1, int(np.ceil((hi[0] - lo[0]) / cell)))
    nz = max(1, int(np.ceil((hi[2] - lo[2]) / cell)))
    v = data.vertices[data.triangles]  # (m, 3, 3)
    x0 = np.clip(((v[:, :, 0].min(1) - origin[0]) / cell).astype(int), 0, nx - 1)
    x1 = np.clip(((v[:, :, 0].max(1) - origin[0]) / cell).astype(int), 0, nx - 1)
    z0 = np.clip(((v[:, :, 2].min(1) - origin[1]) / cell).astype(int), 0, nz - 1)
    z1 = np.clip(((v[:, :, 2].max(1) - origin[1]) / cell).astype(int), 0, nz - 1)
    buckets: list[list[int]] = [[] for _ in range(nx * nz)]
    for t in range(len(v)):
        for gz in range(z0[t], z1[t] + 1):
            row = gz * nx
            for gx in range(x0[t], x1[t] + 1):
                buckets[row + gx].append(t)
    offsets = np.zeros(nx * nz + 1, np.uint32)
    offsets[1:] = np.cumsum([len(b) for b in buckets])
    indices = np.fromiter((t for b in buckets for t in b), dtype=np.uint32, count=int(offsets[-1]))
    return origin, cell, nx, nz, offsets, indices


def write_collision(data: CollisionData, env_index: dict[int, int], path: Path,
                    version: int = F.COLLISION_VERSION) -> dict:
    """Write a DSC file. version=1 writes DSC1, the same layout without the source-filter part bits;
    it exists only for exports pinned to bundles made before DSC2 (see dsconv.merchant_camera)."""
    if version not in (1, F.COLLISION_VERSION):
        raise ValueError(f"unsupported collision version {version}")
    source_bits = F.COLL_PART_SOURCE_FILTER | (0xFF << F.COLL_PART_FILTER_SHIFT) if version == 1 else 0
    origin, cell, nx, nz, offsets, indices = build_grid(data)
    lo, hi = data.bounds
    w = F.ContainerWriter(F.COLLISION_MAGIC, version)
    w.add_section("INFO", F.COLLISION_INFO.pack(*lo, *hi, float(origin[0]), float(origin[1]), cell, nx, nz,
                                                0, 0, 0, 0, 0), 1)
    w.add_section("CVTX", data.vertices.astype("<f4").tobytes(), len(data.vertices))
    tri_rec = np.zeros(len(data.triangles), dtype=[("v", "<u4", 3), ("part", "<u2"), ("mat", "u1"), ("flags", "u1")])
    tri_rec["v"] = data.triangles
    tri_rec["part"] = data.tri_part
    tri_rec["mat"] = data.tri_material
    tri_rec["flags"] = data.tri_flags
    w.add_section("CTRI", tri_rec.tobytes(), len(tri_rec))
    parts = b"".join(F.COLL_PART.pack(F.fixed_str(p.name, 16), *p.display_groups, *p.navmesh_groups,
                                       env_index.get(p.env_id, -1) if p.env_id is not None else -1,
                                       *p.aabb_min, *p.aabb_max, p.flags & ~source_bits) for p in data.parts)
    w.add_section("CPRT", parts, len(data.parts))
    w.add_section("GRDO", offsets.astype("<u4").tobytes(), len(offsets))
    w.add_section("GRDI", indices.astype("<u4").tobytes(), len(indices))
    if len(data.nav_vertices) > 0xFFFF:
        raise ValueError("navmesh has more than 65535 vertices")
    w.add_section("NVTX", data.nav_vertices.astype("<f4").tobytes(), len(data.nav_vertices))
    w.add_section("NTRI", b"".join(F.NAV_TRIANGLE.pack(*v, *adj, flags, nav) for v, adj, flags, nav in
                                   data.nav_triangles), len(data.nav_triangles))
    blob = w.build()
    path.write_bytes(blob)
    return {"triangles": int(len(data.triangles)), "vertices": int(len(data.vertices)), "parts": len(data.parts),
            "grid": [nx, nz, cell], "grid_refs": int(len(indices)), "nav_triangles": len(data.nav_triangles),
            "walkable_fraction": float(data.tri_flags.mean()) if len(data.tri_flags) else 0.0,
            "missing_models": data.missing_models, "bytes": len(blob)}
