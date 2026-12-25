"""Guard for render-mesh simplification (both LODs): reject results that add defects to the source.

meshoptimizer's position-only reducers can turn triangles against the authored normals, add zero-area
triangles and pull open/UV-chart boundaries (out/dark-surfaces-transparency-20261203). Every result is
compared with its own source mesh in model space; only *new* triangles (index triples that are not a
source triangle with the same winding) can carry a defect, so authored flips, two-sided sheets and source
degenerates are not counted against the reducer.

A rejected result is retried along a bounded, deterministic list of paths (existing border constraint,
attribute-aware metric, smaller error). LOD0 may fall back to the source triangles within a map-level
budget (see geometry.place_instances); LOD1 falls back to the chosen LOD0 triangles, so it never exceeds
LOD0. Meshes that stay unresolved keep their least-defective attempt and are reported with the reason.
"""
from __future__ import annotations

import ctypes

import meshoptimizer as mo
import numpy as np
from meshoptimizer._loader import find_library
from scipy.spatial import cKDTree

GUARD_VERSION = 4
ZERO_AREA_M2 = 1e-10          # model space; new triangles this small never rasterize and are dropped
DEFECT_MIN_M2 = 0.01          # orientation / UV-fold area below this is not a violation ...
DEFECT_RATIO = 0.005          # ... above it, a violation past this share of the kept area ...
DEFECT_MAX_M2 = 0.5           # ... or past this absolute area (very large meshes)
BORDER_ERROR_RATIO = 2.0      # removed boundary vertex -> nearest kept boundary edge, in units of the error
BUDGET_RATIO = 0.03           # per map and LOD: instance-weighted triangles and GPU bytes the guard may add
INDEX_BYTES = 2               # the scene writer stores 16-bit indices
NEAR = 16                     # segment pieces looked at first for each removed boundary vertex
BOUNDARY_NOMINAL_M2 = 0.05    # ranking weight of a boundary-only repair (no defect area)

# meshoptimizer 0.22 (MESHOPTIMIZER_VERSION 220, the library the `meshoptimizer` 0.2.30a0 wheel builds):
#   size_t meshopt_simplifyWithAttributes(unsigned int* destination, const unsigned int* indices,
#       size_t index_count, const float* vertex_positions, size_t vertex_count, size_t vertex_positions_stride,
#       const float* vertex_attributes, size_t vertex_attributes_stride, const float* attribute_weights,
#       size_t attribute_count, const unsigned char* vertex_lock, size_t target_index_count, float target_error,
#       unsigned int options, float* result_error);
# The Python wrapper of that version declares no argtypes, so the call goes through this prototype.
_P = ctypes.POINTER
_ARGTYPES = [_P(ctypes.c_uint), _P(ctypes.c_uint), ctypes.c_size_t, _P(ctypes.c_float), ctypes.c_size_t,
             ctypes.c_size_t, _P(ctypes.c_float), ctypes.c_size_t, _P(ctypes.c_float), ctypes.c_size_t,
             _P(ctypes.c_ubyte), ctypes.c_size_t, ctypes.c_float, ctypes.c_uint, _P(ctypes.c_float)]
_simplify_attributes = None


def _attributes_fn():
    global _simplify_attributes
    if _simplify_attributes is None:
        # find_library knows the platform's file name (.pyd on Windows, .so elsewhere). A handle of our own keeps
        # the prototype below off the function object the Python wrapper uses.
        fn = ctypes.CDLL(find_library()).meshopt_simplifyWithAttributes
        fn.argtypes, fn.restype = _ARGTYPES, ctypes.c_size_t
        _simplify_attributes = fn
    return _simplify_attributes


def simplify_attributes(positions: np.ndarray, normals: np.ndarray, tris: np.ndarray, error_m: float,
                        min_ratio: float, lock_border: bool) -> np.ndarray:
    """Indexed reduction whose metric also weighs vertex normals (a normal turned by 90 degrees costs about
    one error unit), absolute error, optional border lock."""
    indices = np.ascontiguousarray(tris.reshape(-1), dtype=np.uint32)
    pos = np.ascontiguousarray(positions, dtype=np.float32)
    attr = np.ascontiguousarray(normals, dtype=np.float32)
    weights = np.full(3, error_m, dtype=np.float32)
    dest = np.zeros_like(indices)
    err = np.zeros(1, dtype=np.float32)
    f = ctypes.c_float
    target = max(3, int(len(indices) * min_ratio) // 3 * 3)
    opts = (mo.SIMPLIFY_LOCK_BORDER if lock_border else 0) | mo.SIMPLIFY_ERROR_ABSOLUTE
    count = _attributes_fn()(dest.ctypes.data_as(_P(ctypes.c_uint)), indices.ctypes.data_as(_P(ctypes.c_uint)),
                             len(indices), pos.ctypes.data_as(_P(f)), len(pos), 12, attr.ctypes.data_as(_P(f)), 12,
                             weights.ctypes.data_as(_P(f)), 3, None, target, error_m, opts, err.ctypes.data_as(_P(f)))
    if count < 3 or count > len(indices):
        return tris
    return dest[:count].reshape(-1, 3).astype(tris.dtype)


def simplify_held(positions: np.ndarray, tris: np.ndarray, error_m: float, min_ratio: float, lock_border: bool,
                  held: np.ndarray, normals: np.ndarray | None = None) -> tuple[np.ndarray, float]:
    """geometry.simplify_mesh (or, with `normals`, simplify_attributes) with single vertices kept in place. Returns the
    triangles, possibly none, and the achieved error."""
    indices = np.ascontiguousarray(tris.reshape(-1), dtype=np.uint32)
    pos = np.ascontiguousarray(positions, dtype=np.float32)
    lock = np.ascontiguousarray(held, dtype=np.uint8)
    dest = np.zeros_like(indices)
    err = np.zeros(1, dtype=np.float32)
    f = ctypes.c_float
    attr, weights = None, None
    if normals is not None:
        attr = np.ascontiguousarray(normals, dtype=np.float32)
        weights = np.full(3, error_m, dtype=np.float32)
    target = max(3, int(len(indices) * min_ratio) // 3 * 3)
    opts = (mo.SIMPLIFY_LOCK_BORDER if lock_border else 0) | mo.SIMPLIFY_ERROR_ABSOLUTE
    count = _attributes_fn()(dest.ctypes.data_as(_P(ctypes.c_uint)), indices.ctypes.data_as(_P(ctypes.c_uint)),
                             len(indices), pos.ctypes.data_as(_P(f)), len(pos), 12,
                             None if attr is None else attr.ctypes.data_as(_P(f)), 0 if attr is None else 12,
                             None if attr is None else weights.ctypes.data_as(_P(f)), 0 if attr is None else 3,
                             lock.ctypes.data_as(_P(ctypes.c_ubyte)), target, error_m, opts, err.ctypes.data_as(_P(f)))
    return dest[:count].reshape(-1, 3).astype(tris.dtype), float(err[0])


def _keys(tris: np.ndarray, n: int) -> np.ndarray:
    """Rotation-invariant, winding-preserving key per triangle."""
    t = tris.astype(np.int64)
    r = np.argmin(t, axis=1)
    rows = np.arange(len(t))
    a, b, c = t[rows, r], t[rows, (r + 1) % 3], t[rows, (r + 2) % 3]
    return (a * n + b) * n + c


def _edges(tris: np.ndarray) -> np.ndarray:
    e = np.concatenate([tris[:, [0, 1]], tris[:, [1, 2]], tris[:, [2, 0]]]).astype(np.int64)
    return np.sort(e, axis=1)


def _boundary(tris: np.ndarray) -> np.ndarray:
    """Index-space boundary edges (open borders and split UV/attribute seams): used by one triangle."""
    if len(tris) == 0:
        return np.zeros((0, 2), np.int64)
    e = _edges(tris)
    n = int(e.max()) + 1
    key, counts = np.unique(e[:, 0] * n + e[:, 1], return_counts=True)
    key = key[counts == 1]
    return np.stack([key // n, key % n], axis=1)


def _point_segment_min(points: np.ndarray, a: np.ndarray, b: np.ndarray) -> np.ndarray:
    """Distance of each point to the nearest segment. Long segments are cut, the pieces' centres go into a tree: the
    nearest NEAR centres settle a point unless a farther piece could still reach nearer; those points see every piece."""
    length = np.linalg.norm(b - a, axis=1)
    limit = max(float(np.median(length)), float(length.sum()) / (4 * len(a) + 4096), 1e-6)
    cuts = np.maximum(np.ceil(length / limit), 1).astype(np.int64)
    owner = np.repeat(np.arange(len(a)), cuts)
    step = np.arange(len(owner)) - np.repeat(np.cumsum(cuts) - cuts, cuts)
    centre = a[owner] + (b - a)[owner] * ((step + 0.5) / cuts[owner])[:, None]
    ab = b - a
    ll = np.maximum((ab * ab).sum(1), 1e-30)

    def exact(p, segment):
        t = np.clip(((p - a[segment]) * ab[segment]).sum(-1) / ll[segment], 0.0, 1.0)
        return np.linalg.norm(p - (a[segment] + t[..., None] * ab[segment]), axis=-1)
    k = min(NEAR, len(centre))
    far, index = cKDTree(centre).query(points, k=k)
    far, index = far.reshape(len(points), k), index.reshape(len(points), k)
    out = exact(points[:, None, :], owner[index]).min(1)
    if k < len(centre):
        half = float((length / cuts).max()) / 2
        for i in np.nonzero(far[:, -1] - half < out)[0]:
            out[i] = exact(points[i], np.arange(len(a))).min()
    return out


class SourceFacts:
    """Per-mesh source data the guard compares every attempt with."""

    def __init__(self, mesh):
        self.pos = mesh.positions.astype(np.float64)
        self.nrm = mesh.normals.astype(np.float64)
        self.n = len(self.pos)
        self.tris = mesh.triangles
        self.keys = np.sort(_keys(self.tris, self.n))
        uv = getattr(mesh, "uv0", None)
        self.uv = uv.astype(np.float64) if uv is not None and len(uv) == self.n else None
        self.vertex_uv_sign = None
        if self.uv is not None:
            s = np.sign(self._uv_cross(self.tris))
            self.vertex_uv_sign = np.zeros(self.n)
            for k in range(3):
                np.add.at(self.vertex_uv_sign, self.tris[:, k], s)
        border = _boundary(self.tris)
        self.border_vertices = np.unique(border)

    def _uv_cross(self, tris):
        u = self.uv
        d1, d2 = u[tris[:, 1]] - u[tris[:, 0]], u[tris[:, 2]] - u[tris[:, 0]]
        c = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
        return np.where(np.abs(c) > 1e-12, c, 0.0)

    def defects(self, tris: np.ndarray) -> dict:
        tris = np.asarray(tris)
        if len(tris) == 0:
            return dict(triangles=0, area_m2=0.0, new_zero=0, new_flip_m2=0.0, new_uv_fold_m2=0.0, border_m=0.0)
        t = tris.astype(np.int64)
        p0, p1, p2 = self.pos[t[:, 0]], self.pos[t[:, 1]], self.pos[t[:, 2]]
        fn = np.cross(p1 - p0, p2 - p0)
        area = 0.5 * np.linalg.norm(fn, axis=1)
        new = ~np.isin(_keys(t, self.n), self.keys)
        zero = area <= ZERO_AREA_M2
        vn = self.nrm[t[:, 0]] + self.nrm[t[:, 1]] + self.nrm[t[:, 2]]
        # Source space: a front face's cross(p1 - p0, p2 - p0) opposes its vertex normals.
        flip = new & ~zero & ((fn * vn).sum(1) > 0) & (np.linalg.norm(vn, axis=1) > 1e-6)
        fold_area = 0.0
        if self.vertex_uv_sign is not None:
            expect = np.sign(self.vertex_uv_sign[t].sum(1))
            fold = new & ~zero & (expect != 0) & (np.sign(self._uv_cross(t)) == -expect)
            fold_area = float(area[fold].sum())
        border = 0.0
        if len(self.border_vertices):
            removed = np.setdiff1d(self.border_vertices, np.unique(t), assume_unique=True)
            if len(removed):
                kept = _boundary(t)
                if len(kept) == 0:
                    border = float("inf")
                else:
                    border = float(_point_segment_min(self.pos[removed], self.pos[kept[:, 0]],
                                                      self.pos[kept[:, 1]]).max())
        return dict(triangles=int(len(t)), area_m2=float(area.sum()), new_zero=int((new & zero).sum()),
                    new_flip_m2=float(area[flip].sum()), new_uv_fold_m2=fold_area, border_m=border)


def strip_new_zero(facts: "SourceFacts", tris: np.ndarray) -> tuple[np.ndarray, int]:
    """Drop new zero-area triangles (they never rasterize); source degenerates stay. A result made only of new
    zero-area triangles is kept as it is: it then violates new_zero_area instead of becoming an empty mesh."""
    if len(tris) == 0:
        return tris, 0
    t = tris.astype(np.int64)
    p0, p1, p2 = facts.pos[t[:, 0]], facts.pos[t[:, 1]], facts.pos[t[:, 2]]
    area = 0.5 * np.linalg.norm(np.cross(p1 - p0, p2 - p0), axis=1)
    drop = (area <= ZERO_AREA_M2) & ~np.isin(_keys(t, facts.n), facts.keys)
    if drop.all():
        return tris, 0
    return (tris[~drop], int(drop.sum())) if drop.any() else (tris, 0)


def violations(d: dict, error_m: float) -> list[str]:
    def big(a):
        return a > DEFECT_MIN_M2 and (a > DEFECT_RATIO * d["area_m2"] or a > DEFECT_MAX_M2)
    out = []
    if d["new_zero"]:
        out.append("new_zero_area")
    if big(d["new_flip_m2"]):
        out.append("orientation")
    if big(d["new_uv_fold_m2"]):
        out.append("uv_fold")
    if d["border_m"] > BORDER_ERROR_RATIO * error_m:
        out.append("boundary")
    return out


def gpu_bytes(tris: np.ndarray, stride: int) -> int:
    """Bytes the scene writer stores for one triangle set: every referenced vertex once plus 16-bit indices."""
    return int(len(np.unique(tris)) * stride + tris.size * INDEX_BYTES) if len(tris) else 0


def evaluate(facts: SourceFacts, attempts, error_m: float, allow_empty: bool = True, stride: int = 24) -> dict:
    """Production first; if it violates, every other attempt too. New zero-area triangles are dropped
    from each attempt before it is judged (never down to an empty result). Returns the production choice and the
    passing options, cheapest in GPU bytes first. With allow_empty=False (LOD0) an empty result violates "empty";
    the far LOD may vanish."""
    options = []
    for i, (name, err, thunk) in enumerate(attempts):
        res = thunk()
        tris, achieved = res if isinstance(res, tuple) else (res, err)
        tris, dropped = strip_new_zero(facts, tris)
        d = facts.defects(tris)
        v = violations(d, error_m) + ([] if allow_empty or len(tris) else ["empty"])
        options.append(dict(path=name, tris=tris, error_m=float(achieved), violations=v, dropped_zero=dropped,
                            defect_m2=d["new_flip_m2"] + d["new_uv_fold_m2"], border_m=d["border_m"],
                            bytes=gpu_bytes(tris, stride)))
        if i == 0 and not v:
            break
    order = [a[0] for a in attempts]
    return dict(production=options[0], passing=sorted((o for o in options if not o["violations"]),
                                                      key=lambda o: (o["bytes"], len(o["tris"]), order.index(o["path"]))))


def summary(o: dict) -> dict:
    return dict(path=o["path"], triangles=int(len(o["tris"])), bytes=int(o["bytes"]), violations=o["violations"],
                dropped_zero=o["dropped_zero"], defect_m2=round(o["defect_m2"], 5),
                border_m=round(min(o["border_m"], 1e9), 4))
