"""Render-geometry processing: simplification, streaming cells, material batches, quantised vertices.

Pipeline per placed model: simplify each mesh in model space (absolute error, borders locked so
neighbouring meshes stay watertight) -> place in runtime space -> split triangles into XZ streaming
cells by centroid -> one chunk per (cell, part) with per-material batches -> vertex-cache/fetch
optimisation -> 16-bit quantisation relative to the chunk bounds.
"""
from __future__ import annotations

import logging
import math
from dataclasses import dataclass, field

import meshoptimizer as mo
import numpy as np

from . import coords
from . import formats as F
from .flver_import import MeshData, ModelData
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


def _lod0_attempts(mesh: MeshData, error_m: float, min_ratio: float, lock_border: bool):
    from .simplify_guard import simplify_attributes
    return [("production", error_m, lambda: simplify_mesh(mesh, error_m, min_ratio, lock_border)),
            ("lock_border", error_m, lambda: simplify_mesh(mesh, error_m, min_ratio, True)),
            ("attributes", error_m, lambda: simplify_attributes(mesh.positions, mesh.normals, mesh.triangles,
                                                                error_m, min_ratio, True)),
            ("error/2", error_m / 2, lambda: simplify_mesh(mesh, error_m / 2, min_ratio, True)),
            ("error/4", error_m / 4, lambda: simplify_mesh(mesh, error_m / 4, min_ratio, True))]


def _lod1_attempts(mesh: MeshData, error_m: float):
    from .simplify_guard import simplify_attributes
    return [("production", error_m, lambda: simplify_far(mesh, error_m)),
            ("lock_border", error_m, lambda: simplify_mesh(mesh, error_m, 0.0, True)),
            ("attributes", error_m, lambda: simplify_attributes(mesh.positions, mesh.normals, mesh.triangles,
                                                                error_m, 0.0, True)),
            ("error/2", error_m / 2, lambda: simplify_mesh(mesh, error_m / 2, 0.0, True))]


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


def guarded_simplification(uses: dict, error_m: float, min_ratio: float, lock_border: bool,
                           lod1_error_m: float) -> tuple[dict, dict, dict]:
    """Guarded LOD0/LOD1 triangles per unique (model, mesh index); `uses` maps it to (mesh, instances).

    See simplify_guard: production stays unless it adds defects; repairs come from a bounded list of
    paths, the LOD0 source or (LOD1) the chosen LOD0, within BUDGET_RATIO of each LOD's production
    triangles and GPU bytes per map. Meshes left over keep production and carry the reason."""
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
    ev0 = {ck: (SG.evaluate(facts[ck], _lod0_attempts(m, error_m, min_ratio, lock_border), error_m, allow_empty=False,
                            stride=stride[ck])
                if ck in facts and error_m > 0 else dict(production=keep(ck, m), passing=[]))
           for ck, (m, _n) in uses.items()}
    source = {ck: dict(keep(ck, m), path="source") for ck, (m, _n) in uses.items()}
    prod0 = totals(ev0)
    lod0, used0 = _allocate(uses, ev0, source, (SG.BUDGET_RATIO * prod0[0], SG.BUDGET_RATIO * prod0[1]))
    lod1, used1, prod1 = {}, (0, 0), (0, 0)
    if lod1_error_m > 0:
        ev1 = {ck: (SG.evaluate(facts[ck], _lod1_attempts(m, lod1_error_m), lod1_error_m, stride=stride[ck])
                    if ck in facts else dict(production=keep(ck, m), passing=[]))
               for ck, (m, _n) in uses.items()}
        # The far LOD may fall back to the chosen LOD0 only when that LOD0 itself passed the guard.
        fall = {ck: (dict(lod0[ck], path="lod0", violations=[]) if lod0[ck]["resolved"] else
                     dict(ev1[ck]["production"])) for ck in uses}
        prod1 = totals(ev1)
        lod1, used1 = _allocate(uses, ev1, fall, (SG.BUDGET_RATIO * prod1[0], SG.BUDGET_RATIO * prod1[1]))
    report = dict(guard_version=SG.GUARD_VERSION, budget_ratio=SG.BUDGET_RATIO,
                  production_lod0_triangles=int(prod0[0]), added_lod0_triangles=int(used0[0]),
                  production_lod0_bytes=int(prod0[1]), added_lod0_bytes=int(used0[1]),
                  production_lod1_triangles=int(prod1[0]), added_lod1_triangles=int(used1[0]),
                  production_lod1_bytes=int(prod1[1]), added_lod1_bytes=int(used1[1]),
                  unresolved_lod0=sorted(f"{k[0]}#{k[1]}" for k, r in lod0.items() if not r["resolved"]),
                  unresolved_lod1=sorted(f"{k[0]}#{k[1]}" for k, r in lod1.items() if not r["resolved"]))
    return lod0, lod1, report


def _guard_summary(rec: dict) -> dict:
    from . import simplify_guard as SG
    return SG.summary(rec) | {"resolved": rec["resolved"], "tried": rec.get("tried", [])} | (
        {"reason": rec["reason"]} if "reason" in rec else {})


def place_instances(instances: list[Instance], reg: MaterialRegistry, error_m: float, min_ratio: float,
                    lock_border: bool, stats: dict, lod1_error_m: float = 0.0,
                    guard_report: dict | None = None) -> list[WorldMesh]:
    uses: dict[tuple[str, int], list] = {}
    for inst in instances:
        for mesh in inst.model.meshes:
            uses.setdefault((inst.model.name, mesh.mesh_index), [mesh, 0])[1] += 1
    lod0, lod1_rec, budget = guarded_simplification(uses, error_m, min_ratio, lock_border, lod1_error_m)
    if guard_report is not None:
        guard_report.update(budget)
    out: list[WorldMesh] = []
    for inst in instances:
        for mesh in inst.model.meshes:
            key = mesh.material.key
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
                                 inst.part_index if inst.independent_visibility else -1))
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


def _uv_scale(uv: np.ndarray) -> float:
    m = float(np.abs(uv).max()) if len(uv) else 0.0
    if m <= 0.0:
        return 1.0 / 1024.0
    return 2.0 ** math.ceil(math.log2(m / 32767.0)) if m > 32767.0 / 4096.0 else 1.0 / 4096.0


def _encode_vertices(m: WorldMesh, vidx: np.ndarray, dq_scale: np.ndarray, dq_offset: np.ndarray):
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
    pos, nrm, col, uv0, uv1, uv2, tris = [], [], [], [], [], [], []
    base = 0
    for m, t in parts:
        used, inv = np.unique(t.reshape(-1), return_inverse=True)
        pos.append(m.positions[used])
        nrm.append(m.normals[used])
        col.append(m.colors[used])
        uv0.append(m.uv[0][used])
        uv1.append(m.uv[1][used])
        uv2.append(m.uv[2][used])
        tris.append(inv.reshape(-1, 3).astype(np.int64) + base)
        base += len(used)
    first = parts[0][0]
    return WorldMesh(np.concatenate(pos), np.concatenate(nrm), np.concatenate(col),
                     [np.concatenate(uv0), np.concatenate(uv1), np.concatenate(uv2)], np.concatenate(tris),
                     first.material, first.vertex_format, first.part_index, first.category, first.draw_groups)


def _emit_batches(m: WorldMesh, mat: int, scale: np.ndarray, offset: np.ndarray) -> tuple[list[BatchOut], int]:
    tris = m.triangles
    out, count, start = [], 0, 0
    while start < len(tris):
        # Split so each batch addresses <= 65535 vertices (16-bit indices).
        end = len(tris)
        while len(np.unique(tris[start:end].reshape(-1))) > MAX_BATCH_VERTICES:
            end = start + (end - start) // 2
        local_tris, vidx = _optimise(tris[start:end], len(m.positions))
        vbytes, uv_scale = _encode_vertices(m, vidx, scale, offset)
        out.append(BatchOut(mat, m.vertex_format, vbytes, local_tris.astype("<u2").tobytes(), len(vidx),
                            local_tris.size, uv_scale))
        count += len(local_tris)
        start = end
    return out, count


def build_cells(meshes: list[WorldMesh], cell_size: float) -> list[CellOut]:
    """Chunk = (cell, category, draw groups, visibility owner): only co-visible parts share a chunk,
    and all meshes of one material inside a chunk share a batch (fewer draw calls)."""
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

    cells: dict[tuple, CellOut] = {}
    for (ck, cat, dg, owner), lods in sorted(groups.items(), key=lambda kv: (str(kv[0][0]), kv[0][1], kv[0][2], kv[0][3])):
        if ck not in cells:
            cells[ck] = CellOut(0, 0, F.CELL_ALWAYS_LOADED) if ck == ("bg",) else CellOut(ck[0], ck[1], 0)
        cell = cells[ck]
        pts = np.concatenate([m.positions[t.reshape(-1)] for lod in lods for lst in lod.values() for m, t in lst])
        mn, mx = pts.min(0).astype(np.float64), pts.max(0).astype(np.float64)
        offset = (mn + mx) * 0.5
        scale = np.maximum((mx - mn) * 0.5 / 32767.0, 1e-5)
        part = owner if owner>=0 else min(m.part_index for lod in lods for lst in lod.values() for m, _ in lst)
        chunk = ChunkOut(0, part, cat, list(dg), mn, mx, scale, offset)
        for lod, by_mat in enumerate(lods):
            lod_batches = []
            for mat in sorted(by_mat):
                batches, count = _emit_batches(_merge(by_mat[mat]), mat, scale, offset)
                lod_batches += batches
                if lod == 0:
                    chunk.triangles += count
                else:
                    chunk.lod1_triangles += count
            if lod == 0:
                chunk.batches = share_vertex_buffers(lod_batches)
            else:
                chunk.lod1_batches = share_vertex_buffers(lod_batches)
        cell.chunks.append(chunk)
    ordered = list(cells.values())
    for ci, c in enumerate(ordered):
        for ch in c.chunks:
            ch.cell = ci
    return ordered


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
