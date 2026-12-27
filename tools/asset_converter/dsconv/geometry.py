"""Render-geometry processing: simplification, streaming cells, material batches, quantised vertices.

Pipeline per placed model: simplify each mesh in model space (absolute error; the borders it shares with
other meshes stay closed and thin pieces survive, see piece_borders) -> place in runtime space -> split
triangles into XZ streaming cells by centroid -> one chunk per (cell, part) with per-material batches ->
vertex-cache/fetch optimisation -> 16-bit positions on one grid for all chunks of the usual size.
"""
from __future__ import annotations

import logging
import math
from dataclasses import dataclass, field, replace

import meshoptimizer as mo
import numpy as np

from . import coords
from . import formats as F
from .flver_import import MeshData, ModelData
from .foliage_sway import along_one_axis
from .materials import MaterialKey

_LOG = logging.getLogger(__name__)
MAX_BATCH_VERTICES = 0xFFFF


# ------------------------------------------------------------------------------------------------
# Simplification

def _is_cutout(mesh: MeshData) -> bool:
    return mesh.alpha_cutout if mesh.alpha_cutout is not None else (
        mesh.material.key is not None and mesh.material.key.blend == F.BLEND_ALPHATEST)


def _has_uv_seams(mesh: MeshData) -> bool:
    # Position-only welding cannot choose between the different UV charts at a
    # coincident source vertex. Keep those indexed boundaries in the far LOD.
    order = np.lexsort(mesh.positions.T)
    a, b = order[:-1], order[1:]
    same = np.all(mesh.positions[a] == mesh.positions[b], axis=1)
    return any(np.any(same & np.any(uv[a] != uv[b], axis=1))
               for uv in (mesh.uv0, mesh.uv1, mesh.uv2))


def simplify_mesh(mesh: MeshData, error_m: float, min_ratio: float, lock_border: bool = True) -> tuple[np.ndarray, float]:
    """Return simplified triangles (indices into the original vertex arrays) and the achieved error."""
    tris = mesh.triangles
    if error_m <= 0.0 or len(tris) < 16:
        return tris, 0.0
    indices = np.ascontiguousarray(tris.reshape(-1), dtype=np.uint32)
    positions = np.ascontiguousarray(mesh.positions, dtype=np.float32)
    # Cutout geometry carries the texture's silhouette. Collapsing an open card
    # border can clip its leaf mask even when positional error is small. Preserve
    # those boundaries; opaque architecture retains the profile's existing path.
    lock_border = lock_border or _is_cutout(mesh)
    dest = np.zeros_like(indices)
    target = max(3, int(len(indices) * min_ratio) // 3 * 3)
    err = np.zeros(1, dtype=np.float32)
    count = mo.simplify(dest, indices, positions, target_index_count=target, target_error=error_m,
                        options=(mo.SIMPLIFY_LOCK_BORDER if lock_border else 0) | mo.SIMPLIFY_ERROR_ABSOLUTE,
                        result_error=err)
    if count < 3:
        return tris, 0.0
    return dest[:count].reshape(-1, 3), float(err[0])


def simplify_far(mesh: MeshData, error_m: float) -> np.ndarray:
    """Far LOD: position-only reduction for seamless meshes; indexed reduction for UV charts.
    Meshes smaller than the error can vanish entirely, which is intended at LOD distance."""
    tris = mesh.triangles
    if error_m <= 0.0 or len(tris) < 16:
        return tris
    if _is_cutout(mesh):
        # Topology-free welding connects/drops independent cutout cards and
        # changes their UV masks. Reuse the bounded topology-preserving reducer.
        return simplify_mesh(mesh,error_m,0.0,lock_border=True)[0]
    if _has_uv_seams(mesh):
        # The indexed reducer respects the split source charts. Opaque borders
        # still use the existing reduction policy; only cutout silhouettes lock.
        return simplify_mesh(mesh,error_m,0.0,lock_border=False)[0]
    indices = np.ascontiguousarray(tris.reshape(-1), dtype=np.uint32)
    positions = np.ascontiguousarray(mesh.positions, dtype=np.float32)
    extent = float(np.max(positions.max(0) - positions.min(0)))
    dest = np.zeros_like(indices)
    count = mo.simplify_sloppy(dest, indices, positions, target_index_count=max(3, len(indices) // 100 // 3 * 3),
                               target_error=min(1.0, error_m / max(extent, 1e-3)))
    return dest[:count].reshape(-1, 3)


# ------------------------------------------------------------------------------------------------
# Scene assembly

@dataclass
class Instance:
    part_index: int
    category: int
    model: ModelData
    linear: np.ndarray
    translate: np.ndarray
    draw_groups: list[int]
    independent_visibility: bool = False


@dataclass
class TexUsage:
    world_area: float = 0.0
    uv_area: float = 0.0

    def metres_per_uv(self) -> float:
        if self.uv_area <= 1e-12:
            return 0.0
        return math.sqrt(self.world_area / self.uv_area)


@dataclass
class WorldMesh:
    """One mesh placed in runtime space (vertex arrays already transformed)."""
    positions: np.ndarray
    normals: np.ndarray
    colors: np.ndarray
    uv: list[np.ndarray]           # tc0, tc1, tc2 in GL convention (t = 1 - v)
    triangles: np.ndarray
    material: int
    vertex_format: int
    part_index: int
    category: int
    draw_groups: list[int]
    triangles_lod1: np.ndarray | None = None
    visibility_owner: int = -1
    sway: np.ndarray | None = None  # (n,) float32 in [-1, 1]: how far the wind moves a vertex along the material's axis


@dataclass
class BatchOut:
    material: int
    vertex_format: int
    vertex_bytes: bytes
    index_bytes: bytes
    vertex_count: int
    index_count: int
    uv_scale: tuple[float, float, float]
    group: "VertexGroup | None" = None   # shared vertex buffer (set by share_vertex_buffers)


@dataclass(eq=False)
class VertexGroup:
    """Vertices of several batches of one chunk/LOD/format, so the runtime configures the attribute
    buffer once per group instead of once per draw call (CPU submission cost on the Old 3DS)."""
    vertex_format: int
    vertex_bytes: bytes
    vertex_count: int


def share_vertex_buffers(batches: list[BatchOut]) -> list[BatchOut]:
    """Pack batches with the same vertex format into groups of <= 65535 vertices; indices are rebased
    into the group. Batch order is kept within a format; vertex data per batch is unchanged."""
    out: list[BatchOut] = []
    by_vf: dict[int, list[BatchOut]] = {}
    for b in batches:
        by_vf.setdefault(b.vertex_format, []).append(b)
    for vf in sorted(by_vf):
        pending: list[BatchOut] = []

        def flush():
            if not pending:
                return
            group = VertexGroup(vf, b"".join(x.vertex_bytes for x in pending), sum(x.vertex_count for x in pending))
            base = 0
            for x in pending:
                idx = np.frombuffer(x.index_bytes, dtype="<u2").astype(np.int64) + base
                out.append(BatchOut(x.material, vf, b"", idx.astype("<u2").tobytes(), group.vertex_count,
                                    x.index_count, x.uv_scale, group))
                base += x.vertex_count
            pending.clear()

        count = 0
        for b in by_vf[vf]:
            if count + b.vertex_count > MAX_BATCH_VERTICES:
                flush()
                count = 0
            pending.append(b)
            count += b.vertex_count
        flush()
    return out


@dataclass
class ChunkOut:
    cell: int
    part: int
    category: int
    draw_groups: list[int]
    aabb_min: np.ndarray
    aabb_max: np.ndarray
    dq_scale: np.ndarray
    dq_offset: np.ndarray
    batches: list[BatchOut] = field(default_factory=list)
    triangles: int = 0
    lod1_batches: list[BatchOut] = field(default_factory=list)
    lod1_triangles: int = 0


@dataclass
class CellOut:
    gx: int
    gz: int
    flags: int
    chunks: list[ChunkOut] = field(default_factory=list)


class MaterialRegistry:
    def __init__(self):
        self.keys: list[MaterialKey] = []
        self._index: dict[MaterialKey, int] = {}
        self.usage: dict[tuple[str, int], TexUsage] = {}  # (texture, uv set) -> usage

    def get(self, key: MaterialKey) -> int:
        if key not in self._index:
            self._index[key] = len(self.keys)
            self.keys.append(key)
        return self._index[key]

    def textures(self) -> list[tuple[str, int]]:
        """(name, kind) for every referenced texture, deterministic order."""
        seen: dict[str, int] = {}
        for k in self.keys:
            for name, kind in ((k.diffuse, F.TEX_DIFFUSE), (k.lightmap, F.TEX_LIGHTMAP), (k.diffuse2, F.TEX_DIFFUSE)):
                if name and name not in seen:
                    seen[name] = kind
        return list(seen.items())


def _record_usage(reg: MaterialRegistry, key: MaterialKey, pos: np.ndarray, uvs: list[np.ndarray], tris: np.ndarray):
    a, b, c = pos[tris[:, 0]], pos[tris[:, 1]], pos[tris[:, 2]]
    world = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
    for name, uv_set in ((key.diffuse, 0), (key.lightmap, 1), (key.diffuse2, 2)):
        if not name:
            continue
        uv = uvs[uv_set]
        ua, ub, uc = uv[tris[:, 0]], uv[tris[:, 1]], uv[tris[:, 2]]
        uv_area = 0.5 * np.abs((ub[:, 0] - ua[:, 0]) * (uc[:, 1] - ua[:, 1]) - (uc[:, 0] - ua[:, 0]) * (ub[:, 1] - ua[:, 1]))
        ok = uv_area > 1e-9
        u = reg.usage.setdefault((name, uv_set), TexUsage())
        u.world_area += float(world[ok].sum())
        u.uv_area += float(uv_area[ok].sum())


def _lod0_attempts(reduce, error_m: float, min_ratio: float, lock_border: bool):
    """`reduce`: the mesh's piece_borders.PieceReducer. Every attempt keeps the same shared borders."""
    return [("production", error_m, lambda: reduce(error_m, min_ratio, lock_border)),
            ("lock_border", error_m, lambda: reduce(error_m, min_ratio, True)),
            ("attributes", error_m, lambda: reduce(error_m, min_ratio, True, by_normals=True)),
            ("error/2", error_m / 2, lambda: reduce(error_m / 2, min_ratio, True)),
            ("error/4", error_m / 4, lambda: reduce(error_m / 4, min_ratio, True))]


# False: the far level is simplify_far's alone. It is smaller and loses thin pieces; the recipe sets it for the two maps whose
# linear memory has no room for more (build_system/ports/convert_map.py).
FAR_KEEPS_PIECES = True


def _lod1_attempts(mesh: MeshData, reduce, error_m: float, lock_border: bool, near: np.ndarray):
    """`near`: the chosen LOD0 triangles, the finest a thin piece may come back to."""
    from .piece_borders import FAR_OUTLINE

    def far(error, lock, by_normals=False):
        return lambda: reduce(error, 0.0, lock, by_normals, FAR_OUTLINE, near)

    def production():
        if not FAR_KEEPS_PIECES:
            return simplify_far(mesh, error_m), error_m
        tris, achieved = far(error_m, lock_border)()
        if reduce.share(tris) < FAR_OUTLINE and not reduce.held.any():
            merged = simplify_far(mesh, error_m)  # nothing but small pieces: grass stays as a few large triangles
            if reduce.share(merged) > reduce.share(tris):
                return merged, error_m
        return tris, achieved
    return [("production", error_m, production), ("lock_border", error_m, far(error_m, True)),
            ("attributes", error_m, far(error_m, True, True)), ("error/2", error_m / 2, far(error_m / 2, True))]


def _allocate(uses: dict, evaluated: dict, fallback: dict, budget: tuple) -> tuple[dict, tuple]:
    """Per (model, mesh): production unless it violates the guard. A violating mesh takes its cheapest
    passing option in GPU bytes (or `fallback`, which always passes). Repairs that add triangles or bytes are
    admitted most benefit (instance-weighted defect area) per added byte first, while both the triangle and the
    byte budget (`budget` = (triangles, bytes)) hold. Returns the choice and the (triangles, bytes) used."""
    from . import simplify_guard as SG
    budget_tris, budget_bytes = budget
    chosen, pending = {}, []
    for ck, ev in evaluated.items():
        prod = ev["production"]
        chosen[ck] = dict(prod, resolved=not prod["violations"], tried=[SG.summary(o) for o in [prod] + ev["passing"]])
        if not prod["violations"]:
            continue
        n = uses[ck][1]
        option = ev["passing"][0] if ev["passing"] else fallback[ck]
        if option["violations"]:  # LOD1 whose LOD0 fallback is itself unresolved: nothing passing to admit
            chosen[ck]["reason"] = "no passing repair: the LOD0 fallback is unresolved"
            continue
        cost_t = n * (len(option["tris"]) - len(prod["tris"]))
        cost_b = n * (option["bytes"] - prod["bytes"])
        benefit = n * (prod["defect_m2"] + (SG.BOUNDARY_NOMINAL_M2 if "boundary" in prod["violations"] else 0.0))
        pending.append((-(benefit / max(cost_b, 1)), cost_b, cost_t, ck, option))
    used_t = used_b = 0
    for _rank, cost_b, cost_t, ck, option in sorted(pending, key=lambda x: (x[0], x[1], x[3])):
        if (cost_t <= 0 and cost_b <= 0) or (used_t + max(cost_t, 0) <= budget_tris and
                                             used_b + max(cost_b, 0) <= budget_bytes):
            used_t += max(cost_t, 0)
            used_b += max(cost_b, 0)
            chosen[ck] = dict(option, resolved=True, tried=chosen[ck]["tried"], production=SG.summary(evaluated[ck]["production"]))
        else:
            chosen[ck]["reason"] = (f"repair ({option['path']}, +{cost_t} instance triangles, +{cost_b} bytes) over "
                                    "the map budget")
    return chosen, (used_t, used_b)


# The far level's surface: what one mesh may lose, what each KB that brings it back must bring, and a limit on the whole.
SURFACE_KEPT, SURFACE_M2_PER_KB, SURFACE_BUDGET = 0.8, 2.0, 0.05


def _surface(mesh: MeshData, triangles: np.ndarray) -> float:
    p = mesh.positions[triangles.astype(np.int64)].astype(np.float64)
    return float(0.5 * np.linalg.norm(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]), axis=1).sum())


def _keep_surface(uses: dict, near: dict, far: dict, triangles: int) -> dict:
    """The far level's error is as thick as a branch: trunks keep their outline and lose a third of their surface, and the
    leaves hang in the air. A mesh that lost more than SURFACE_KEPT allows takes the near level's triangles in `far`, those
    that bring back the most surface per byte first, while the added ones stay below SURFACE_BUDGET of `triangles`."""
    from . import simplify_guard as SG
    pending = []
    for ck, (mesh, n) in uses.items():
        whole, bytes_ = _surface(mesh, near[ck]["tris"]), near[ck]["bytes"] - far[ck]["bytes"]
        lost = whole - _surface(mesh, far[ck]["tris"])
        if lost > (1.0 - SURFACE_KEPT) * whole and bytes_ > 0 and lost >= SURFACE_M2_PER_KB * bytes_ / 1024:
            pending.append((-lost / bytes_, ck, n * lost, n * (len(near[ck]["tris"]) - len(far[ck]["tris"])), n * bytes_))
    kept = dict(meshes=0, surface_m2=0.0, triangles=0, bytes=0, left=0)
    for _rank, ck, lost, more, bytes_ in sorted(pending):
        if kept["triangles"] + more > SURFACE_BUDGET * triangles:
            kept["left"] += 1
            continue
        far[ck] = dict(near[ck], path="lod0_surface", production=SG.summary(far[ck]))
        kept = dict(meshes=kept["meshes"] + 1, surface_m2=round(kept["surface_m2"] + lost, 1),
                    triangles=kept["triangles"] + more, bytes=kept["bytes"] + bytes_, left=kept["left"])
    return kept


def guarded_simplification(uses: dict, error_m: float, min_ratio: float, lock_border: bool, lod1_error_m: float,
                           welded: dict | None = None,
                           held: tuple[dict, dict] = ({}, {}), far_surface: bool = False) -> tuple[dict, dict, dict]:
    """Guarded LOD0/LOD1 triangles per unique (model, mesh index); `uses` maps it to (mesh, instances).

    See simplify_guard: production stays unless it adds defects; repairs come from a bounded list of
    paths, the LOD0 source or (LOD1) the chosen LOD0, within BUDGET_RATIO of each LOD's production
    triangles and GPU bytes per map. Meshes left over keep production and carry the reason.
    `welded` and `held` (LOD0, LOD1) per mesh: piece_borders.weld and the vertices neighbours share. `far_surface`: see
    _keep_surface."""
    from . import piece_borders as PB
    from . import simplify_guard as SG

    stride = {ck: F.VERTEX_STRIDE[F.VF_BLEND2 if m.material.key is not None and
                                  m.material.key.type == F.MAT_LIGHTMAP_BLEND2 else F.VF_LIGHTMAP]
              for ck, (m, _n) in uses.items()}

    def keep(ck, mesh):
        return dict(path="source_small", tris=mesh.triangles, error_m=0.0, violations=[], dropped_zero=0,
                    defect_m2=0.0, border_m=0.0, bytes=SG.gpu_bytes(mesh.triangles, stride[ck]))

    def totals(ev):
        return (sum(n * len(ev[ck]["production"]["tris"]) for ck, (_m, n) in uses.items()),
                sum(n * ev[ck]["production"]["bytes"] for ck, (_m, n) in uses.items()))
    facts = {ck: SG.SourceFacts(m) for ck, (m, _n) in uses.items() if len(m.triangles) >= 16}
    welded = {ck: (welded or {}).get(ck) for ck in facts}
    welded = {ck: PB.weld(uses[ck][0].positions) if w is None else w for ck, w in welded.items()}
    near, far = ({ck: PB.PieceReducer(uses[ck][0], w, level.get(ck)) for ck, w in welded.items()} for level in held)
    lock = {ck: lock_border or _is_cutout(uses[ck][0]) for ck in facts}
    ev0 = {ck: (SG.evaluate(facts[ck], _lod0_attempts(near[ck], error_m, min_ratio, lock[ck]), error_m, allow_empty=False,
                            stride=stride[ck])
                if ck in facts and error_m > 0 else dict(production=keep(ck, m), passing=[]))
           for ck, (m, _n) in uses.items()}
    source = {ck: dict(keep(ck, m), path="source") for ck, (m, _n) in uses.items()}
    prod0 = totals(ev0)
    lod0, used0 = _allocate(uses, ev0, source, (SG.BUDGET_RATIO * prod0[0], SG.BUDGET_RATIO * prod0[1]))
    lod1, used1, prod1 = {}, (0, 0), (0, 0)
    if lod1_error_m > 0:
        ev1 = {ck: (SG.evaluate(facts[ck], _lod1_attempts(m, far[ck], lod1_error_m, lock[ck], lod0[ck]["tris"]), lod1_error_m,
                                stride=stride[ck])
                    if ck in facts else dict(production=keep(ck, m), passing=[]))
               for ck, (m, _n) in uses.items()}
        # The far LOD may fall back to the chosen LOD0 only when that LOD0 itself passed the guard.
        fall = {ck: (dict(lod0[ck], path="lod0", violations=[]) if lod0[ck]["resolved"] else
                     dict(ev1[ck]["production"])) for ck in uses}
        prod1 = totals(ev1)
        lod1, used1 = _allocate(uses, ev1, fall, (SG.BUDGET_RATIO * prod1[0], SG.BUDGET_RATIO * prod1[1]))
    surface = _keep_surface(uses, lod0, lod1, prod1[0]) if far_surface and lod1 else None
    report = dict(guard_version=SG.GUARD_VERSION, budget_ratio=SG.BUDGET_RATIO,
                  production_lod0_triangles=int(prod0[0]), added_lod0_triangles=int(used0[0]),
                  production_lod0_bytes=int(prod0[1]), added_lod0_bytes=int(used0[1]),
                  production_lod1_triangles=int(prod1[0]), added_lod1_triangles=int(used1[0]),
                  production_lod1_bytes=int(prod1[1]), added_lod1_bytes=int(used1[1]),
                  unresolved_lod0=sorted(f"{k[0]}#{k[1]}" for k, r in lod0.items() if not r["resolved"]),
                  unresolved_lod1=sorted(f"{k[0]}#{k[1]}" for k, r in lod1.items() if not r["resolved"]))
    if surface:
        report["far_surface"] = surface
    return lod0, lod1, report


def _guard_summary(rec: dict) -> dict:
    from . import simplify_guard as SG
    return SG.summary(rec) | {"resolved": rec["resolved"], "tried": rec.get("tried", [])} | (
        {"reason": rec["reason"]} if "reason" in rec else {})


def _shared_borders(instances: list[Instance]) -> tuple[dict, tuple, dict]:
    """piece_borders.weld per mesh that closes the view; per level the vertices it shares with neighbours in any copy; per
    (instance number, mesh index) and level where the shared vertices are. Objects keep their source vertices:
    breakable_mask finds a prop's triangles by them."""
    from . import piece_borders as PB
    welded, placed, copies = {}, [], []
    for n, inst in enumerate(instances):
        for mesh in inst.model.meshes:
            if mesh.material.key is None or mesh.material.key.blend not in (F.BLEND_OPAQUE, F.BLEND_ALPHATEST):
                continue
            ck = (inst.model.name, mesh.mesh_index)
            if ck not in welded:
                welded[ck] = PB.weld(mesh.positions)
            placed.append((ck, coords.to_runtime_points(mesh.positions, inst.linear, inst.translate), mesh.triangles, welded[ck]))
            copies.append((n, mesh.mesh_index))
    near, far = PB.shared_borders(placed)
    places = {copy: moved for copy, moved in zip(copies, zip(near[1], far[1]))
              if instances[copy[0]].category != F.CAT_OBJECT}
    return welded, (near[0], far[0]), places


def _move_borders(m: WorldMesh, near: tuple, far: tuple) -> None:
    """Puts the shared vertices of each level where the neighbours have them (piece_borders). The far level gets vertices of
    its own where its place differs."""
    m.positions[near[0]] = near[1]
    if m.triangles_lod1 is None:
        return
    vertices, places = far[0], far[1].astype(np.float32)
    own = np.isin(vertices, m.triangles_lod1) & (m.positions[vertices] != places).any(axis=1)
    vertices, places = vertices[own], places[own]
    index = np.arange(len(m.positions))
    index[vertices] = len(m.positions) + np.arange(len(vertices))
    m.triangles_lod1 = index[m.triangles_lod1.astype(np.int64)].astype(m.triangles_lod1.dtype)
    m.positions = np.concatenate([m.positions, places])
    m.normals, m.colors = (np.concatenate([a, a[vertices]]) for a in (m.normals, m.colors))
    m.uv = [np.concatenate([a, a[vertices]]) for a in m.uv]
    if m.sway is not None:
        m.sway = np.concatenate([m.sway, m.sway[vertices]])


def place_instances(instances: list[Instance], reg: MaterialRegistry, error_m: float, min_ratio: float,
                    lock_border: bool, stats: dict, lod1_error_m: float = 0.0,
                    guard_report: dict | None = None, far_surface: bool = False) -> list[WorldMesh]:
    uses: dict[tuple[str, int], list] = {}
    for inst in instances:
        for mesh in inst.model.meshes:
            uses.setdefault((inst.model.name, mesh.mesh_index), [mesh, 0])[1] += 1
    welded, held, places = _shared_borders(instances)
    lod0, lod1_rec, budget = guarded_simplification(uses, error_m, min_ratio, lock_border, lod1_error_m, welded, held,
                                                    far_surface)
    if guard_report is not None:
        guard_report.update(budget)
    out: list[WorldMesh] = []
    for n, inst in enumerate(instances):
        for mesh in inst.model.meshes:
            key, sway = mesh.material.key, None
            if mesh.sway is not None:
                way, sway = along_one_axis(coords.to_runtime_points(mesh.sway, inst.linear, 0.0), mesh.sway_vertical)
                key = replace(key, sway=key.sway | way)
            mat = reg.get(key)
            ck = (inst.model.name, mesh.mesh_index)
            tris, err = lod0[ck]["tris"], lod0[ck]["error_m"]
            pos = coords.to_runtime_points(mesh.positions, inst.linear, inst.translate)
            nrm = coords.to_runtime_normals(mesh.normals, inst.linear)
            uvs = [np.column_stack([u[:, 0], 1.0 - u[:, 1]]).astype(np.float32) for u in (mesh.uv0, mesh.uv1, mesh.uv2)]
            _record_usage(reg, key, pos, uvs, mesh.triangles)
            vf = F.VF_BLEND2 if key.type == F.MAT_LIGHTMAP_BLEND2 else F.VF_LIGHTMAP
            lod1 = lod1_rec[ck]["tris"] if lod1_error_m > 0 else None
            out.append(WorldMesh(pos.astype(np.float32), nrm.astype(np.float32), mesh.colors, uvs, tris, mat, vf,
                                 inst.part_index, inst.category, inst.draw_groups, lod1,
                                 inst.part_index if inst.independent_visibility else -1, sway))
            if (n, mesh.mesh_index) in places:
                _move_borders(out[-1], *places[n, mesh.mesh_index])
            s = stats.setdefault(inst.model.name, {"source": 0, "kept": 0, "lod1": 0, "max_error_m": 0.0})
            s["source"] += len(mesh.triangles)
            s["kept"] += len(tris)
            s["lod1"] += len(lod1) if lod1 is not None else len(tris)
            s["max_error_m"] = max(s["max_error_m"], err)
            g = s.setdefault("guard", {})
            if str(mesh.mesh_index) not in g and (lod0[ck]["path"] != "production" or
                                                  (ck in lod1_rec and lod1_rec[ck]["path"] != "production")):
                g[str(mesh.mesh_index)] = {"lod0": _guard_summary(lod0[ck])} | (
                    {"lod1": _guard_summary(lod1_rec[ck])} if ck in lod1_rec else {})
    return out


def classify_background(meshes: list[WorldMesh], play_min: np.ndarray, play_max: np.ndarray, margin: float = 40.0):
    """Meshes that lie outside the playable (collision) volume or are enormous are far background."""
    lo, hi = play_min - margin, play_max + margin
    for m in meshes:
        used = m.positions[np.unique(m.triangles)]
        mn, mx = used.min(0), used.max(0)
        outside = bool(np.any(mx < lo) or np.any(mn > hi))
        huge = bool(np.max(mx - mn) > 600.0)
        if outside or huge:
            m.category = F.CAT_BACKGROUND


# Near scenery: how close to walkable ground a triangle of a background mesh stays part of the world (the fog of the
# console's draw distance hides everything from 32 m on), and the widest one that may (skies and cloud sheets are wider).
NEAR_SCENERY_M = 40.0
WIDEST_NEAR_M = 128.0
FAR_AREA_KEPT = 0.95   # a kept part whose far level has less than this share of its near one has lost some
_FAR_LAYERS = ("sky", "cloud", "shaft", "_fog", "mist")


def _samples(corners: np.ndarray) -> np.ndarray:
    """Corners, middles of the sides and the centre of (n, 3, 3) triangles as (n, 7, 3)."""
    weights = np.array([[1, 0, 0], [0, 1, 0], [0, 0, 1], [.5, .5, 0], [0, .5, .5], [.5, 0, .5], [1 / 3] * 3])
    return np.einsum("wk,tkc->twc", weights, corners.astype(np.float64))


def split_near_scenery(meshes: list[WorldMesh], nav_vertices: np.ndarray, nav_triangles: list[tuple],
                       material_name=lambda material: "") -> list[WorldMesh]:
    """classify_background goes by whole meshes, and a piece can be both: a lava field of 600 m that the player walks
    on. Each background mesh leaves its triangles near the navmesh in the world as a mesh of its own; the rest stays
    background. Vertices are shared, triangles neither change nor repeat. No navmesh: nothing to go by, no split."""
    if not len(nav_triangles):
        return meshes
    from scipy.spatial import cKDTree
    ground = np.asarray(nav_vertices, np.float64)[np.array([t[0] for t in nav_triangles], np.int64)]
    tree = cKDTree(_samples(ground).reshape(-1, 3))

    def near(m: WorldMesh, tris: np.ndarray) -> np.ndarray:
        if not len(tris):
            return np.zeros(0, bool)
        corners = m.positions[tris]
        reach = tree.query(_samples(corners).reshape(-1, 3), distance_upper_bound=NEAR_SCENERY_M)[0]
        return np.isfinite(reach).reshape(len(tris), -1).any(1) & (np.ptp(corners, axis=1).max(1) <= WIDEST_NEAR_M)

    def area(m: WorldMesh, tris: np.ndarray) -> float:
        a, b, c = (m.positions[tris[:, k]].astype(np.float64) for k in range(3))
        return float(np.linalg.norm(np.cross(b - a, c - a), axis=1).sum()) / 2

    out = []
    for m in meshes:
        name = material_name(m.material).lower() if m.category == F.CAT_BACKGROUND else ""
        if m.category != F.CAT_BACKGROUND or any(word in name for word in _FAR_LAYERS):
            out.append(m)
            continue
        lod1 = m.triangles if m.triangles_lod1 is None else m.triangles_lod1
        keep, keep1 = near(m, m.triangles), near(m, lod1)
        if keep.any():
            # Flat ground can have far triangles too wide to be kept: they stay background, which shows its near level
            # around the player, and the kept part's far level is open there. Such a part keeps its near triangles.
            own, own1 = m.triangles[keep], lod1[keep1]
            out.append(replace(m, category=F.CAT_MAP_PIECE, triangles=own,
                               triangles_lod1=own if area(m, own1) < FAR_AREA_KEPT * area(m, own) else own1))
        if not keep.all():
            out.append(replace(m, triangles=m.triangles[~keep], triangles_lod1=lod1[~keep1]))
    return out


def _uv_scale(uv: np.ndarray) -> float:
    m = float(np.abs(uv).max()) if len(uv) else 0.0
    if m <= 0.0:
        return 1.0 / 1024.0
    return 2.0 ** math.ceil(math.log2(m / 32767.0)) if m > 32767.0 / 4096.0 else 1.0 / 4096.0


def _encode_vertices(m: WorldMesh, vidx: np.ndarray, dq_scale: np.ndarray, dq_offset: np.ndarray, near: bool):
    stride = F.VERTEX_STRIDE[m.vertex_format]
    n = len(vidx)
    pos = m.positions[vidx]
    q = np.rint((pos - dq_offset) / dq_scale)
    if np.abs(q).max(initial=0) > 32767:
        raise ValueError("quantisation overflow")
    uvs = [m.uv[i][vidx] for i in range(3)]
    scales = [_uv_scale(uvs[0]), _uv_scale(uvs[1]), _uv_scale(uvs[2]) if m.vertex_format == F.VF_BLEND2 else 1.0]
    dt = [("pos", "<i2", 4), ("nrm", "i1", 4), ("col", "u1", 4), ("tc0", "<i2", 2), ("tc1", "<i2", 2)]
    if m.vertex_format == F.VF_BLEND2:
        dt.append(("tc2", "<i2", 2))
    rec = np.zeros(n, dtype=dt)
    assert rec.dtype.itemsize == stride
    rec["pos"][:, :3] = q.astype(np.int16)
    rec["nrm"][:, :3] = np.clip(np.rint(m.normals[vidx] * 127.0), -127, 127).astype(np.int8)
    if near and m.sway is not None:  # the far level stands still
        rec["nrm"][:, 3] = np.rint(m.sway[vidx] * 127.0).astype(np.int8)
    rec["col"] = np.clip(np.rint(m.colors[vidx] * 255.0), 0, 255).astype(np.uint8)
    rec["tc0"] = np.clip(np.rint(uvs[0] / scales[0]), -32767, 32767).astype(np.int16)
    rec["tc1"] = np.clip(np.rint(uvs[1] / scales[1]), -32767, 32767).astype(np.int16)
    if m.vertex_format == F.VF_BLEND2:
        rec["tc2"] = np.clip(np.rint(uvs[2] / scales[2]), -32767, 32767).astype(np.int16)
    return rec.tobytes(), tuple(scales)


def _optimise(tris: np.ndarray, vertex_count: int) -> tuple[np.ndarray, np.ndarray]:
    """Vertex-cache order for the PICA200 post-transform cache, then vertex-fetch order.

    Returns (local triangle indices, map local vertex -> source vertex).
    """
    used, local = np.unique(tris.reshape(-1), return_inverse=True)
    idx = np.ascontiguousarray(local.astype(np.uint32))
    opt = np.zeros_like(idx)
    mo.optimize_vertex_cache(opt, idx, len(idx), len(used))
    remap = np.zeros(len(used), dtype=np.uint32)
    mo.optimize_vertex_fetch_remap(remap, opt, len(opt), len(used))
    new_idx = remap[opt]
    order = np.zeros(len(used), dtype=np.int64)
    order[remap] = np.arange(len(used))
    return new_idx.reshape(-1, 3), used[order]


def _cell_assignment(m: WorldMesh, tris: np.ndarray, cell_size: float) -> dict[tuple, np.ndarray]:
    if m.category == F.CAT_BACKGROUND:
        return {("bg",): np.arange(len(tris))}
    cen = m.positions[tris].mean(axis=1)
    gx = np.floor(cen[:, 0] / cell_size).astype(np.int64)
    gz = np.floor(cen[:, 2] / cell_size).astype(np.int64)
    packed = gx * 100003 + gz
    out = {}
    for val in np.unique(packed):
        rows = np.nonzero(packed == val)[0]
        out[(int(gx[rows[0]]), int(gz[rows[0]]))] = rows
    return out


def _merge(parts: list[tuple[WorldMesh, np.ndarray]]) -> WorldMesh:
    """Concatenate the referenced vertices of several meshes sharing one material into one mesh."""
    pos, nrm, col, uv0, uv1, uv2, sway, tris = [], [], [], [], [], [], [], []
    base = 0
    for m, t in parts:
        used, inv = np.unique(t.reshape(-1), return_inverse=True)
        pos.append(m.positions[used])
        nrm.append(m.normals[used])
        col.append(m.colors[used])
        uv0.append(m.uv[0][used])
        uv1.append(m.uv[1][used])
        uv2.append(m.uv[2][used])
        sway.append(m.sway[used] if m.sway is not None else np.zeros(len(used), np.float32))
        tris.append(inv.reshape(-1, 3).astype(np.int64) + base)
        base += len(used)
    first = parts[0][0]
    return WorldMesh(np.concatenate(pos), np.concatenate(nrm), np.concatenate(col),
                     [np.concatenate(uv0), np.concatenate(uv1), np.concatenate(uv2)], np.concatenate(tris),
                     first.material, first.vertex_format, first.part_index, first.category, first.draw_groups,
                     sway=np.concatenate(sway))


def _emit_batches(m: WorldMesh, mat: int, scale: np.ndarray, offset: np.ndarray, near: bool) -> tuple[list[BatchOut], int]:
    tris = m.triangles
    out, count, start = [], 0, 0
    while start < len(tris):
        # Split so each batch addresses <= 65535 vertices (16-bit indices).
        end = len(tris)
        while len(np.unique(tris[start:end].reshape(-1))) > MAX_BATCH_VERTICES:
            end = start + (end - start) // 2
        local_tris, vidx = _optimise(tris[start:end], len(m.positions))
        vbytes, uv_scale = _encode_vertices(m, vidx, scale, offset, near)
        out.append(BatchOut(mat, m.vertex_format, vbytes, local_tris.astype("<u2").tobytes(), len(vidx),
                            local_tris.size, uv_scale))
        count += len(local_tris)
        start = end
    return out, count


def _blob_bytes(batches: list[BatchOut]) -> int:
    """Payload of one chunk level: every vertex group once, then the indices (alignment as in streaming_cells)."""
    groups = {}
    for b in batches:
        vertices = b.group.vertex_bytes if b.group is not None else b.vertex_bytes
        groups[id(b.group) if b.group is not None else id(b)] = F.align(len(vertices), 16)
    return sum(groups.values()) + sum(F.align(len(b.index_bytes), 4) for b in batches) + 16


def _halve(lods: list[dict[int, list]]) -> list[list[dict[int, list]]] | None:
    """Both levels of a chunk cut by one plane at the median LOD0 triangle centre, across the longest
    axis (height counts half). Triangles stay whole and unchanged. None when no plane separates them."""
    centroids = np.concatenate([m.positions[t].mean(axis=1) for lst in lods[0].values() for m, t in lst] or
                               [m.positions[t].mean(axis=1) for lst in lods[1].values() for m, t in lst])
    extent = centroids.max(0) - centroids.min(0)
    for axis in sorted((0, 2, 1), key=lambda a: -extent[a] * (1.0 if a != 1 else 0.5)):
        plane = float(np.median(centroids[:, axis]))
        below = centroids[:, axis] < plane
        if not below.any() or below.all():
            continue
        halves = [[{}, {}], [{}, {}]]
        for lod, by_mat in enumerate(lods):
            for mat, lst in by_mat.items():
                for m, t in lst:
                    side = m.positions[t].mean(axis=1)[:, axis] < plane
                    for half, rows in zip(halves, (side, ~side)):
                        if rows.any():
                            half[lod].setdefault(mat, []).append((m, t[rows]))
        return halves
    return None


GATHER_REACH = 8.0      # metres a chunk may grow by to take over a neighbour's few triangles


def _box(entries: list) -> tuple[np.ndarray, np.ndarray]:
    points = np.concatenate([m.positions[t.reshape(-1)] for m, t in entries])
    return points.min(0), points.max(0)


def gather_small_batches(groups: dict[tuple, list[dict[int, list]]], few: int, movable) -> int:
    """Moves a material with fewer than `few` LOD0 triangles in one cell into the chunk of a neighbouring cell that draws
    more of it, when that chunk reaches within GATHER_REACH of them -> batches saved. A draw call costs the console's CPU
    about as much as hundreds of triangles cost its GPU. `movable(material)`: False keeps blended ones, which are sorted."""
    saved = 0
    rooms: dict[tuple, dict] = {}
    for (ck, *rest), lods in groups.items():
        if ck != ("bg",):
            rooms.setdefault(tuple(rest), {})[ck] = lods
    for cells in rooms.values():
        boxes = {ck: _box([e for lst in lods[0].values() for e in lst]) for ck, lods in cells.items() if lods[0]}
        for material in sorted({mat for lods in cells.values() for mat in lods[0]}):
            if not movable(material):
                continue
            counts = {ck: sum(len(t) for _, t in lods[0][material]) for ck, lods in cells.items() if material in lods[0]}
            for ck in sorted(counts, key=lambda c: (counts[c], c)):
                if counts[ck] >= few:
                    break
                lo, hi = _box(cells[ck][0][material])
                near = [c for c in counts if c != ck and counts[c] >= counts[ck] and max(abs(c[0] - ck[0]), abs(c[1] - ck[1])) == 1 and
                        max((boxes[c][0] - lo).max(), (hi - boxes[c][1]).max()) <= GATHER_REACH]
                if not near:
                    continue
                target = max(near, key=lambda c: (counts[c], c))
                for source, sink in zip(cells[ck], cells[target]):
                    if material in source:
                        sink.setdefault(material, []).extend(source.pop(material))
                counts[target] += counts.pop(ck)
                boxes[target] = np.minimum(boxes[target][0], lo), np.maximum(boxes[target][1], hi)
                saved += 1
    for key in [k for k, lods in groups.items() if not any(lods)]:
        del groups[key]
    return saved


FAR_COVER_STEP_M = 0.15     # samples of a triangle on a chunk's edge ...
FAR_COVER_RIM_M = 0.04      # ... and along the edge itself, where a gap can be a narrow wedge
FAR_COVER_INSET_M = 0.002   # how far inside its triangle such a sample lies
FAR_COVER_SLACK_M = 0.005   # a point this close to a far triangle is covered by it
FAR_COVER_LIFT_M = 0.03     # a far surface further off the near one it meets shows a slit under its edge
FAR_COVER_REACH_M = 0.6     # more than the far level moves a surface (Profile.lod1_error_m)
FAR_COVER_OVER_M = 2.0      # a borrowed triangle that reaches further out of a chunk's box is cut to what covers the box
FAR_COVER_ROUGH_M = 0.6     # samples that only tell whether another chunk is around
FAR_COVER_FACING = 0.25     # cosine between a near triangle and the far one that stands for it


def _spread(corners: np.ndarray, step: float, most: int = 64) -> tuple[np.ndarray, np.ndarray]:
    """Points inside (n, 3, 3) triangles, about `step` apart and off the edges -> (points, their triangles)."""
    sides = np.linalg.norm(corners - np.roll(corners, 1, axis=1), axis=2).max(1)
    parts = np.clip(np.ceil(sides / step), 1, most).astype(np.int64)
    points, owner = [], []
    for n in np.unique(parts):
        rows = np.nonzero(parts == n)[0]
        i, j = np.nonzero(np.add.outer(np.arange(n), np.arange(n)) < n)
        b, c = (i + 1 / 3) / n, (j + 1 / 3) / n
        points.append(np.einsum("wk,tkc->twc", np.stack([1 - b - c, b, c], 1), corners[rows]).reshape(-1, 3))
        owner.append(np.repeat(rows, len(b)))
    return np.concatenate(points), np.concatenate(owner)


def _spread_rim(corners: np.ndarray, rim: np.ndarray, most: int = 512) -> tuple[np.ndarray, np.ndarray]:
    """Points just inside the marked sides ((n, 3), side k from corner k) -> (points, their triangles)."""
    row, k = np.nonzero(rim)
    a, b, centre = corners[row, k], corners[row, (k + 1) % 3], corners[row].mean(1)
    side = np.linalg.norm(b - a, axis=1)
    parts = np.clip(np.ceil(side / FAR_COVER_RIM_M), 1, most).astype(np.int64)
    of = np.repeat(np.arange(len(row)), parts)
    along = (np.arange(len(of)) - np.repeat(np.cumsum(parts) - parts, parts) + 0.5) / parts[of]
    points = a[of] + along[:, None] * (b - a)[of]
    inward = centre[of] - points
    reach = np.linalg.norm(inward, axis=1, keepdims=True)
    return points + inward * np.minimum(FAR_COVER_INSET_M / np.maximum(reach, 1e-9), 0.5), row[of]


def _distance_to_triangles(p: np.ndarray, t: np.ndarray) -> np.ndarray:
    """Distance of each point (n, 3) to the sides of its triangle (n, 3, 3)."""
    best = np.full(len(p), np.inf)
    for k in range(3):
        a, side = t[:, k], t[:, (k + 1) % 3] - t[:, k]
        along = np.clip(((p - a) * side).sum(1) / np.maximum((side * side).sum(1), 1e-18), 0.0, 1.0)
        best = np.minimum(best, np.linalg.norm(p - a - along[:, None] * side, axis=1))
    return best


def _distance_along(p: np.ndarray, way: np.ndarray, t: np.ndarray) -> np.ndarray:
    """How far each point (n, 3) is from its triangle (n, 3, 3) along `way` (unit vectors) or against it; inf: it misses."""
    a, b, c = t[:, 0] - p, t[:, 1] - p, t[:, 2] - p
    # Volumes of the way with each side: one sign where it goes through the triangle.
    u, v, w = ((way * np.cross(s, e)).sum(1) for s, e in ((b, c), (c, a), (a, b)))
    size = u + v + w
    slack = 1e-6 * np.abs(size)
    through = (np.abs(size) > 1e-12) & (np.minimum(np.minimum(u, v), w) * np.sign(size) >= -slack)
    size = np.where(through, size, 1.0)
    at = (u[:, None] * a + v[:, None] * b + w[:, None] * c) / size[:, None]
    return np.where(through, np.abs((at * way).sum(1)), np.inf)


def _facing(corners: np.ndarray) -> np.ndarray:
    normal = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
    return normal / np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-18)


class _Borders:
    """Where the triangles of more than one chunk are around: a grid of FAR_COVER_ROUGH_M * 2.5 and its neighbours."""

    def __init__(self, points: np.ndarray, homes: np.ndarray):
        self.origin = points.min(0)
        cells = self._cells(points)
        _, at = np.unique(self._codes(cells) * (int(homes.max()) + 1) + homes, return_index=True)
        cells, homes = cells[at], homes[at]
        step = np.stack(np.meshgrid(*[(-1, 0, 1)] * 3, indexing="ij"), -1).reshape(-1, 3)
        codes = self._codes((cells[:, None] + step).reshape(-1, 3))
        homes = np.repeat(homes, len(step))
        self.codes, first = np.unique(codes, return_inverse=True)
        first = first.reshape(-1)
        self.low, self.high = np.full(len(self.codes), np.iinfo(np.int64).max), np.full(len(self.codes), -1)
        np.minimum.at(self.low, first, homes)
        np.maximum.at(self.high, first, homes)

    def _cells(self, points: np.ndarray) -> np.ndarray:
        return np.floor((points - self.origin) / (FAR_COVER_ROUGH_M * 2.5)).astype(np.int64)

    @staticmethod
    def _codes(cells: np.ndarray) -> np.ndarray:
        x, y, z = (np.clip(cells + 4, 0, (1 << 16) - 1)).T
        return x << 32 | y << 16 | z

    def __call__(self, points: np.ndarray, homes: np.ndarray) -> np.ndarray:
        """Which points have a triangle of a chunk other than their own (`homes`) around."""
        codes = self._codes(self._cells(points))
        at = np.minimum(np.searchsorted(self.codes, codes), len(self.codes) - 1)
        return (self.codes[at] == codes) & ((self.low[at] != homes) | (self.high[at] != homes))


class _Covers:
    """Which triangle covers a point of a surface: it lies above or below it along the surface's normal, faces the same
    way and is within reach. Looks at the triangles that have the nearest samples."""

    def __init__(self, corners: np.ndarray):
        from scipy.spatial import cKDTree
        self.corners, self.facing = corners, _facing(corners)
        samples, self.owner = _spread(corners, FAR_COVER_STEP_M)
        self.tree = cKDTree(samples)

    def around(self, points: np.ndarray, neighbours: int = 12) -> np.ndarray:
        """(points, neighbours): the triangles of the samples nearest to each point."""
        k = min(neighbours, len(self.owner))
        return self.owner[self.tree.query(points, k)[1].reshape(len(points), k)]

    def _over(self, points: np.ndarray, facing: np.ndarray, candidate: np.ndarray) -> np.ndarray:
        """How far above or below each point its candidate is, inf where that does not cover it."""
        away = _distance_along(points, facing, self.corners[candidate])
        return np.where((away <= FAR_COVER_REACH_M) & ((facing * self.facing[candidate]).sum(1) > FAR_COVER_FACING), away, np.inf)

    def open(self, points: np.ndarray, facing: np.ndarray, found: np.ndarray) -> np.ndarray:
        """Rows of the points no triangle of `found` (around() of them; -1: none) covers. A triangle at most
        FAR_COVER_SLACK_M beside a point covers it too: two triangles meet there."""
        left = np.arange(len(points))
        for beside in (False, True):
            for candidate in found.T:
                rows = left[candidate[left] >= 0]
                if beside:
                    closed = _distance_to_triangles(points[rows], self.corners[candidate[rows]]) <= FAR_COVER_SLACK_M
                else:
                    closed = np.isfinite(self._over(points[rows], facing[rows], candidate[rows]))
                left = np.setdiff1d(left, rows[closed], assume_unique=True)
        return left

    def off(self, points: np.ndarray, facing: np.ndarray, found: np.ndarray) -> np.ndarray:
        """How far above or below each point the nearest triangle of `found` that covers it is, inf for none."""
        return np.min([self._over(points, facing, candidate) for candidate in found.T], axis=0)

    def nearest(self, points: np.ndarray, facing: np.ndarray, found: np.ndarray) -> np.ndarray:
        """The nearest triangle of `found` that covers each point, -1 for none."""
        best, distance = np.full(len(points), -1), np.full(len(points), np.inf)
        for candidate in found.T:
            away = self._over(points, facing, candidate)
            better = away < distance
            best[better], distance[better] = candidate[better], away[better]
        return best


def _cut_to_box(corners: np.ndarray, low: np.ndarray, high: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """The parts of (n, 3, 3) triangles inside a box -> ((k, 3, 3) weights of a triangle's corners, their triangles)."""
    parts, owner = [], []
    for i, t in enumerate(corners):
        ring = np.eye(3)
        for axis in range(3):
            for side, sign in ((low[axis], 1.0), (high[axis], -1.0)):
                inside = sign * (ring @ t[:, axis] - side)
                kept = []
                for p, q, u, v in zip(ring, np.roll(ring, -1, axis=0), inside, np.roll(inside, -1)):
                    if u >= 0:
                        kept.append(p)
                    if (u >= 0) != (v >= 0):
                        kept.append(p + (q - p) * (u / (u - v)))
                ring = np.array(kept).reshape(-1, 3)
        parts += [ring[[0, k, k + 1]] for k in range(1, len(ring) - 1)]
        owner += [i] * max(len(ring) - 2, 0)
    return np.array(parts).reshape(-1, 3, 3), np.array(owner, np.int64)


def _borrow(m: WorldMesh, triangles: np.ndarray, low: np.ndarray, high: np.ndarray) -> list[tuple[WorldMesh, np.ndarray]]:
    """What a chunk with the box low..high takes of a neighbour's far triangles. The runtime picks the level by the distance
    to the box, so a long triangle that would carry it away is cut; the cut part lies in the same plane and looks the same."""
    corners = m.positions[triangles].astype(np.float64)
    long = np.maximum(low - corners.min(1), corners.max(1) - high).max(1) > FAR_COVER_OVER_M
    out = [(m, triangles[~long])] if not long.all() else []
    if not long.any():
        return out
    weights, owner = _cut_to_box(corners[long], low - FAR_COVER_REACH_M, high + FAR_COVER_REACH_M)
    if len(owner):
        at, weights = np.repeat(triangles[long][owner], 3, axis=0), weights.reshape(-1, 3)

        def mix(values: np.ndarray) -> np.ndarray:
            return np.einsum("vk,vk...->v...", weights, values[at]).astype(values.dtype)
        out.append((replace(m, positions=mix(m.positions), normals=mix(m.normals), colors=mix(m.colors),
                            uv=[mix(uv) for uv in m.uv], sway=None if m.sway is None else mix(m.sway),
                            triangles=np.arange(len(at)).reshape(-1, 3), triangles_lod1=None), np.arange(len(at)).reshape(-1, 3)))
    return out


def cover_far_borders(pieces: list[list[dict[int, list]]], movable) -> int:
    """`pieces`: [near, far] {material: [(mesh, triangles)]} of every chunk -> far triangles added.
    The runtime picks the level per chunk, and the levels cut a surface along different lines: beside a near chunk, a
    far one left open what the near level gives to it and the far level to its neighbour. A chunk's far level therefore
    also gets the neighbours' far triangles that stand for its own near ones. Where its far surface passes above or
    below the near one of the neighbour, one would see through under the edge: it keeps its own near triangles there.
    `movable(material)`: False leaves out blended ones, which would show twice."""
    homes: dict[tuple[int, int], tuple[WorldMesh, list]] = {}
    for n, lods in enumerate(pieces):
        for level, by_material in enumerate(lods):
            for material, entries in by_material.items():
                for m, t in entries:
                    if m.triangles_lod1 is not None and movable(material):
                        homes.setdefault((id(m), material), (m, [[], []]))[1][level].append((n, t))
    boxes = []
    for lods in pieces:
        corners = [m.positions[np.unique(t)] for level in lods for entries in level.values() for m, t in entries if len(t)]
        boxes.append((np.min([c.min(0) for c in corners], axis=0).astype(np.float64),
                      np.max([c.max(0) for c in corners], axis=0).astype(np.float64)))
    added = 0
    for (_, material), (m, levels) in homes.items():
        if len({n for level in levels for n, _ in level}) < 2 or not levels[0] or not levels[1]:
            continue
        near, far = (np.concatenate([t for _, t in level]) for level in levels)
        near_home, far_home = (np.concatenate([np.full(len(t), n) for n, t in level]) for level in levels)
        # A triangle both levels of its chunk have leaves nothing open.
        _, same = np.unique(np.concatenate([np.column_stack([home, np.sort(t, axis=1)]) for home, t in
                                            ((near_home, near), (far_home, far))]), axis=0, return_inverse=True)
        cut = ~np.isin(same.reshape(-1)[:len(near)], same.reshape(-1)[len(near):])
        if not cut.any():
            continue
        # Sides (by place: a texture seam doubles vertices) no other near triangle of the chunk has are its border;
        # `meets`: those of them a near triangle of another chunk has.
        used, corner = np.unique(near, return_inverse=True)
        place = np.unique(m.positions[used], axis=0, return_inverse=True)[1].reshape(-1)[corner.reshape(-1)].reshape(-1, 3)
        sides = np.sort(np.stack([place, np.roll(place, -1, axis=1)], 2).reshape(-1, 2), axis=1)
        _, which, count = np.unique(np.column_stack([np.repeat(near_home, 3), sides]), axis=0,
                                    return_inverse=True, return_counts=True)
        rim = (count[which.reshape(-1)] == 1).reshape(-1, 3)
        _, which, count = np.unique(sides, axis=0, return_inverse=True, return_counts=True)
        meets = rim & (count[which.reshape(-1)] > 1).reshape(-1, 3)
        near, near_home, rim, meets = near[cut], near_home[cut], rim[cut], meets[cut]
        near_p, far_p = (m.positions[t].astype(np.float64) for t in (near, far))
        borrowed = _neighbours_covers(near_p, near_home, rim, far_p, far_home)
        for n, rows in borrowed.items():
            taken = _borrow(m, far[rows], *boxes[n])
            pieces[n][1].setdefault(material, []).extend(taken)
            added += sum(len(t) for _, t in taken)
        for n, rows in _lifted_borders(near_p, near_home, meets, far_p, far_home, borrowed).items():
            pieces[n][1].setdefault(material, []).append((m, near[rows]))
            added += len(rows)
    return added


def _neighbours_covers(near_p, near_home, rim, far_p, far_home) -> dict[int, np.ndarray]:
    """{chunk: rows of the other chunks' far triangles that cover what its own leave open of its near ones}"""
    # Only where another chunk's far triangles are around: the rest is inside.
    far_rough, far_of = _spread(far_p, FAR_COVER_ROUGH_M, 512)
    rough, of = _spread(near_p, FAR_COVER_ROUGH_M, 512)
    beside = _Borders(rough, np.zeros(len(rough), np.int64))(far_rough, np.full(len(far_rough), -1))
    if not beside.any():
        return {}
    far_rough, far_of = far_rough[beside], far_of[beside]
    borders = _Borders(far_rough, far_home[far_of])
    edge = np.unique(of[borders(rough, near_home[of])])
    if not len(edge):
        return {}
    near_p, near_home, rim = near_p[edge], near_home[edge], rim[edge]
    points, of = (np.concatenate(a) for a in zip(_spread(near_p, FAR_COVER_STEP_M), _spread_rim(near_p, rim)))
    look = borders(points, near_home[of])
    if not look.any():
        return {}
    points, of = points[look], of[look]
    around = np.unique(far_of[_Borders(points, np.zeros(len(points), np.int64))(far_rough, np.full(len(far_rough), -1))])
    if not len(around):  # the grid of `borders` lies otherwise: what it found is out of reach
        return {}
    far_p, far_home = far_p[around], far_home[around]
    covers = _Covers(far_p)
    found = covers.around(points)
    facing = _facing(near_p)
    out = {}
    for n in np.unique(near_home[of]):
        here = near_home[of] == n
        at, towards, candidates = points[here], facing[of[here]], found[here]
        mine = far_home == n
        if mine.any():
            left = covers.open(at, towards, np.where(mine[candidates], candidates, -1))
            at, towards, candidates = at[left], towards[left], candidates[left]
        rows = covers.nearest(at, towards, candidates)
        other = (rows >= 0) & ~mine[rows]
        at, towards, rows = at[other], towards[other], rows[other]
        if len(at) and mine.any():  # few are left: look at the chunk's own triangles alone, small ones may crowd round
            own = _Covers(far_p[mine])
            rows = rows[own.open(at, towards, own.around(at))]
        if len(rows):
            out[int(n)] = around[np.unique(rows)]
    return out


def _lifted_borders(near_p, near_home, meets, far_p, far_home, borrowed) -> dict[int, np.ndarray]:
    """{chunk: rows of its near triangles that meet another chunk's (side `meets`) where its far level, with the
    `borrowed` triangles, covers them from above or below without touching them}"""
    points, of = _spread_rim(near_p, meets) if meets.any() else (np.zeros((0, 3)), np.zeros(0, np.int64))
    facing = _facing(near_p)
    low, high = far_p.min(1) - FAR_COVER_REACH_M, far_p.max(1) + FAR_COVER_REACH_M
    out = {}
    for n in np.unique(near_home[of]):
        here = near_home[of] == n
        at, rows = points[here], of[here]
        own = far_home == n
        own[borrowed.get(int(n), np.zeros(0, np.int64))] = True
        own &= (low <= at.max(0)).all(1) & (high >= at.min(0)).all(1)
        if own.any():
            covers = _Covers(far_p[own])
            off = covers.off(at, facing[rows], covers.around(at))
            rows = np.unique(rows[(off > FAR_COVER_LIFT_M) & np.isfinite(off)])
            if len(rows):
                out[int(n)] = rows
    return out


def build_cells(meshes: list[WorldMesh], cell_size: float, max_chunk_bytes: int = 0, few_triangles: int = 0,
                movable=lambda material: True) -> list[CellOut]:
    """Chunk = (cell, category, draw groups, visibility owner): only co-visible parts share a chunk,
    and all meshes of one material inside a chunk share a batch (fewer draw calls).
    `max_chunk_bytes` > 0 cuts a chunk whose LOD0 or LOD1 payload is larger into several with the same
    owner; it does not touch smaller chunks or the always loaded background cell.
    `few_triangles` > 0: see gather_small_batches."""
    # groups[(cell, category, draw groups, visibility owner)][lod][material] -> [(mesh, triangles)]
    groups: dict[tuple, list[dict[int, list]]] = {}
    for m in meshes:
        if len(m.triangles) == 0:
            continue
        lods = [m.triangles, m.triangles_lod1 if m.triangles_lod1 is not None else m.triangles]
        for lod, tris in enumerate(lods):
            for ck, rows in _cell_assignment(m, tris, cell_size).items():
                # Chunk.part is the runtime visibility owner. An event-addressable object must
                # never share it with another object, even when material and draw groups match.
                key = (ck, m.category, tuple(m.draw_groups), m.visibility_owner)
                g = groups.setdefault(key, [{}, {}])
                g[lod].setdefault(m.material, []).append((m, tris[rows]))
    if few_triangles:
        gather_small_batches(groups, few_triangles, movable)

    cells: dict[tuple, CellOut] = {}
    chunks: list[tuple[CellOut, list, tuple]] = []
    for (ck, cat, dg, owner), lods in sorted(groups.items(), key=lambda kv: (str(kv[0][0]), kv[0][1], kv[0][2], kv[0][3])):
        if ck not in cells:
            cells[ck] = CellOut(0, 0, F.CELL_ALWAYS_LOADED) if ck == ("bg",) else CellOut(ck[0], ck[1], 0)
        cell = cells[ck]
        pending = [lods]
        while pending:
            piece = pending.pop(0)
            chunk = _build_chunk(piece, cat, dg, owner) if max_chunk_bytes else None
            if max_chunk_bytes and ck != ("bg",) and \
                    max(_blob_bytes(chunk.batches), _blob_bytes(chunk.lod1_batches)) > max_chunk_bytes:
                halves = _halve(piece)
                if halves is not None:
                    pending = halves + pending
                    continue
            chunks.append((cell, piece, (cat, dg, owner)))
    cover_far_borders([piece for cell, piece, _ in chunks if cell.flags != F.CELL_ALWAYS_LOADED], movable)
    for cell, piece, about in chunks:
        cell.chunks.append(_build_chunk(piece, *about))
    ordered = list(cells.values())
    for ci, c in enumerate(ordered):
        for ch in c.chunks:
            ch.cell = ci
    return ordered


POSITION_STEP = 2.0 ** -11   # metres: half a millimetre, enough for chunks of up to 32 m


def _position_grid(low: np.ndarray, high: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """(scale, offset) of a chunk's 16-bit positions: per axis the smallest power of two from POSITION_STEP that spans
    it, the offset a multiple of it. Chunks of the usual size round a point both have to the same place."""
    half = (high - low) * 0.5
    scale = POSITION_STEP * 2.0 ** np.maximum(np.ceil(np.log2(np.maximum(half, 1e-9) / (POSITION_STEP * 32766.0))), 0.0)
    return scale, np.rint((low + high) * 0.5 / scale) * scale


def _build_chunk(lods: list[dict[int, list]], cat: int, dg: tuple, owner: int) -> ChunkOut:
    pts = np.concatenate([m.positions[t.reshape(-1)] for lod in lods for lst in lod.values() for m, t in lst])
    mn, mx = pts.min(0).astype(np.float64), pts.max(0).astype(np.float64)
    scale, offset = _position_grid(mn, mx)
    part = owner if owner>=0 else min(m.part_index for lod in lods for lst in lod.values() for m, _ in lst)
    chunk = ChunkOut(0, part, cat, list(dg), mn, mx, scale, offset)
    for lod, by_mat in enumerate(lods):
        lod_batches = []
        for mat in sorted(by_mat):
            batches, count = _emit_batches(_merge(by_mat[mat]), mat, scale, offset, lod == 0)
            lod_batches += batches
            if lod == 0:
                chunk.triangles += count
            else:
                chunk.lod1_triangles += count
        if lod == 0:
            chunk.batches = share_vertex_buffers(lod_batches)
        else:
            chunk.lod1_batches = share_vertex_buffers(lod_batches)
    return chunk


def make_marker_mesh(pos: np.ndarray, size: tuple[float, float, float], color: tuple[int, int, int]) -> tuple:
    """Axis-aligned box resting on `pos`, CCW faces outward (runtime space)."""
    sx, sy, sz = size[0] / 2, size[1], size[2] / 2
    c = np.array([[x, y, z] for x in (-sx, sx) for y in (0, sy) for z in (-sz, sz)], dtype=np.float32) + pos
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    centre = c.mean(axis=0)
    verts, normals, tris = [], [], []
    for f in faces:
        a, b, cc = c[f[0]], c[f[1]], c[f[2]]
        n = np.cross(b - a, cc - a)
        n /= np.linalg.norm(n)
        if np.dot(n, c[list(f)].mean(axis=0) - centre) < 0:
            f, n = f[::-1], -n
        base = len(verts)
        for i in f:
            verts.append(c[i])
            normals.append(n)
        tris += [(base, base + 1, base + 2), (base, base + 2, base + 3)]
    verts = np.array(verts, dtype=np.float32)
    col = np.tile(np.array([*color, 255], dtype=np.float32) / 255.0, (len(verts), 1))
    return verts, np.array(normals, dtype=np.float32), col, np.array(tris, dtype=np.uint32)
