"""How much of a skinned character a 240-line screen needs: a lighter surface from nearby, the lightest farther off.

The game's characters, armour and weapons carry three face sets per mesh over the same vertices: the full surface
(flags 0) and machine-made ones with about 60 % (1) and 20 % (2) of its triangles. The PC game changes between them at
default_LodBank's distances (10 m and 25 m for a medium enemy, NpcParam.defaultLodParamId 11). A console pixel covers
13 mm at 3 m, so nobody can see the full surface: the 13,322 triangles of a suit of armour lie on 4,500 pixels there.

- An enemy from nearby: level 1, reduced by NEAR_ERROR more, half a pixel at 3 m.
- Farther off: level 2, or our own reduction where the game's loses thin limbs.
- The player's own pieces: the full surface near the camera, farther off what an enemy shows from nearby.

The lighter surface comes with the distance it strays from the full one, and the renderer takes it where that is under
a pixel (engine/renderer/character_lod.h). Both share the vertices, bone palettes, materials and display bits; only
their indices differ.
"""
from __future__ import annotations

from types import SimpleNamespace

import numpy as np
from scipy.spatial import cKDTree

from . import formats as F, geometry as G
from .model_reduction import palette_order

NEAR_ERROR = 0.008     # metres the reducer may move the surface seen from nearby
FACE_ERROR = 0.002     # the same for a face (parts FC_*, FG_*): its features are small and it is looked at
NEAR_STRAY = 0.012, 0.002  # farther than this from the full surface (metres, or a part of the model's size), level 1
                       # is no start for it
FAR_ERRORS = 0.02, 0.04  # the same for the surface farther off, tried against the game's level 2
SHARE = 99.0           # "strays" means this % of the surface lies no farther away
PIXEL = 0.00434        # metres a pixel covers per metre of distance: 240 lines, 55 degrees
SEEN = 3.0, 30.0       # metres from the camera an enemy is drawn at
WORTH = 0.9, 300       # a far surface is written when it leaves less than this part of the triangles over that range
                       # and spares at least so many where it is shown
NONE = np.zeros((0, 3), np.int64)


def surfaces(mesh) -> list[np.ndarray]:
    """The mesh's triangles at the game's three levels of detail. A level it lacks is its next finer one (the same
    array), or empty for the pieces the game's reducer made of triangles between meshes: only lighter levels have them."""
    own = {fs.flags: fs.triangulate(mesh.can_use_0xffff_separators).astype(np.int64)
           for fs in mesh.face_sets if fs.flags in (0, 1, 2)}
    return [next((own[k] for k in range(level, -1, -1) if k in own), NONE) for level in range(3)]


def reduced(mesh: dict, tris: np.ndarray, error: float) -> np.ndarray:
    shape = SimpleNamespace(triangles=tris, positions=mesh["pos"], alpha_cutout=False, material=SimpleNamespace(key=None))
    return G.simplify_mesh(shape, error, 0.0)[0].astype(np.int64)  # open edges stay: another mesh may continue there


def choose(meshes: list[dict], detail: str) -> np.ndarray:
    """Sets the triangles every mesh shows nearby (`tris`) and farther off (`far`) from its `levels`.

    `detail` is "far" (an enemy), "own" (the player's pieces) or "full" (the full surface alone: a face in a close-up).
    Returns the corners of the full surface for `stray`.
    """
    parts: dict = {}
    for m in meshes:
        parts.setdefault(m["part"], []).append(m)
    for part, own in parts.items():
        if detail == "full":
            for m in own:
                m["tris"], m["far"] = m["levels"][0], NONE
            continue
        surface = corners(own, lambda m: m["levels"][0])
        allowed = max(NEAR_STRAY[0], NEAR_STRAY[1] * float(np.ptp(surface.reshape(-1, 3), axis=0).max(initial=0.0)))
        error = FACE_ERROR if part.startswith(("FC_", "FG_")) else NEAR_ERROR
        for level in (1, 0):
            for m in own:
                m["tris"] = reduced(m, m["levels"][level], error)
            if stray(surface, corners(own, lambda m: m["tris"])) <= allowed:
                break
    full = corners(meshes, lambda m: m["levels"][0])
    if detail == "own":
        for m in meshes:
            m["tris"], m["far"] = m["levels"][0], m["tris"]
    elif detail == "far":
        for m, tris in zip(meshes, lightest(meshes, full)):
            m["far"] = tris
    return full


def lightest(meshes: list[dict], full: np.ndarray) -> list[np.ndarray]:
    """The surface farther off: the one that leaves the fewest triangles over the distances a character is seen from."""
    options = [[m["levels"][2] if m["levels"][2] is not m["levels"][0] else reduced(m, m["tris"], FAR_ERRORS[0]) for m in meshes]]
    options += [[reduced(m, m["tris"], error) for m in meshes] for error in FAR_ERRORS]
    near = sum(len(m["tris"]) for m in meshes)

    def cost(option) -> float:
        surface = [m["pos"][t] for m, t in zip(meshes, option) if len(t)]
        return drawn(near, sum(map(len, option)), stray(full, np.concatenate(surface))) if surface else np.inf
    return min(options, key=cost)


def drawn(near: int, far: int, strays: float) -> float:
    """The triangles of a character at an average distance when `far` of them show it from where they stray a pixel."""
    start = float(np.clip(strays / PIXEL, *SEEN))
    return (near * (start - SEEN[0]) + far * (SEEN[1] - start)) / (SEEN[1] - SEEN[0])


def pays(near: int, far: int, strays: float) -> bool:
    return far + WORTH[1] <= near and drawn(near, far, strays) < WORTH[0] * near


def corners(meshes: list[dict], of) -> np.ndarray:
    """The triangles `of(mesh)` as places [triangle, corner, axis]."""
    out = [m["pos"][of(m)] for m in meshes if len(of(m))]
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def stray(one: np.ndarray, other: np.ndarray, samples: int = 2000) -> float:
    """Metres within which SHARE % of each of two surfaces lies from the other one."""
    if not len(one) or not len(other):
        return 0.0 if len(one) == len(other) else float("inf")
    rng, worst = np.random.default_rng(0), 0.0
    for a, b in ((one, other), (other, one)):
        points, _ = scatter(a, samples, rng)
        # The nearest triangle is one of those with a near point: every one has its middle, a large one more.
        near, owner = scatter(b, 40 * samples, rng)
        near, owner = np.concatenate([near, b.mean(axis=1)]), np.concatenate([owner, np.arange(len(b))])
        candidates = b[owner[cKDTree(near).query(points, k=32)[1]]]
        worst = max(worst, float(np.percentile(distance(points[:, None], candidates).min(axis=1), SHARE)))
    return worst


def scatter(tris: np.ndarray, count: int, rng) -> tuple[np.ndarray, np.ndarray]:
    """Points spread evenly over the triangles, and the triangle of each."""
    area = np.linalg.norm(np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0]), axis=1)
    if area.sum() <= 0:
        area = np.ones(len(tris))
    owner = rng.choice(len(tris), count, p=area / area.sum())
    r, s = np.sqrt(rng.random((count, 1))), rng.random((count, 1))
    a, b, c = np.moveaxis(tris[owner], 1, 0)
    return a * (1 - r) + b * r * (1 - s) + c * r * s, owner


def distance(p: np.ndarray, tris: np.ndarray) -> np.ndarray:
    """From points [..., 3] to triangles [..., 3 corners, 3]."""
    a, b, c = np.moveaxis(tris, -2, 0)
    n = np.cross(b - a, c - a)
    square = np.maximum((n * n).sum(-1), 1e-18)
    edge = np.full(np.broadcast_shapes(p.shape, a.shape)[:-1], np.inf)
    inside = square > 1e-16  # a flat triangle is only its edges
    for s, e in ((a, b), (b, c), (c, a)):
        d, q = e - s, p - s
        t = np.clip((q * d).sum(-1) / np.maximum((d * d).sum(-1), 1e-18), 0, 1)
        edge = np.minimum(edge, np.linalg.norm(q - t[..., None] * d, axis=-1))
        inside = inside & ((np.cross(d, q) * n).sum(-1) >= 0)
    return np.where(inside, np.abs(((p - a) * n).sum(-1)) / np.sqrt(square), edge)


def by_material(meshes: list[dict]) -> list[dict]:
    """The meshes of one material as one mesh, so that they share draws."""
    groups: dict = {}
    for m in meshes:
        groups.setdefault(m["mat"], []).append(m)
    out = []
    for mat, own in groups.items():
        start = np.cumsum([0] + [len(m["pos"]) for m in own])
        joined = {k: np.concatenate([m[k] for m in own]) for k in ("pos", "nrm", "uv", "bones", "w")}
        out.append(dict(mat=mat, **joined, **{k: np.concatenate([m[k] + s for m, s in zip(own, start)]) for k in ("tris", "far")}))
    return out


def draws(mesh: dict, limit: int = F.MAX_PALETTE) -> list[dict]:
    """The mesh as draws of at most `limit` bones each: its palette `pal`, `tris` and `far`."""
    used = [frozenset(int(b) for b, w in zip(row, weights) if w > 0) for row, weights in zip(mesh["bones"], mesh["w"])]
    both = np.concatenate([np.column_stack([mesh[k], np.full(len(mesh[k]), i)]) for i, k in enumerate(("tris", "far"))])
    out: list[dict] = []
    for *tri, light in palette_order(both, mesh["bones"], mesh["w"], limit):
        bones = used[tri[0]] | used[tri[1]] | used[tri[2]]
        if len(bones) > limit:
            raise ValueError(f"a triangle needs more than {limit} bones")
        if not out or len(out[-1]["bones"] | bones) > limit:
            out.append(dict(pal=[], bones=set(), tris=[], far=[]))
        d = out[-1]
        d["pal"] += sorted(bones - d["bones"])
        d["bones"] |= bones
        d["far" if light else "tris"].append(tri)
    return [dict(pal=d["pal"], **{k: np.array(d[k], np.int64).reshape(-1, 3) for k in ("tris", "far")}) for d in out]


def indices(tris: np.ndarray, far: np.ndarray, count: int) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """A draw's vertices, those of the far level alone last, and both levels as triangles of them."""
    near, order = G._optimise(tris, count) if len(tris) else (NONE, np.zeros(0, np.int64))
    extra = far.reshape(-1)[~np.isin(far.reshape(-1), order)]
    extra = extra[np.sort(np.unique(extra, return_index=True)[1])]
    order = np.concatenate([order, extra])
    place = np.zeros(count, np.int64)
    place[order] = np.arange(len(order))
    light = place[far]
    if len(light):
        fast = np.zeros(light.size, np.uint32)
        G.mo.optimize_vertex_cache(fast, np.ascontiguousarray(light.reshape(-1), np.uint32), light.size, len(order))
        light = fast.reshape(-1, 3)
    if len(order) > G.MAX_BATCH_VERTICES:
        raise ValueError(f"a draw of {len(order)} vertices")
    return order, near, light


def bone_spheres(meshes: list[dict], count: int) -> list[tuple]:
    """Per bone the bind-pose sphere (x, y, z, radius) round the vertices it moves; radius -1 without any."""
    points: list[list] = [[] for _ in range(count)]
    for m in meshes:
        drawn = np.unique(np.concatenate([m["tris"].reshape(-1), m["far"].reshape(-1)]))
        for k in range(m["w"].shape[1]):
            sel = drawn[m["w"][drawn, k] > 0]
            for b in np.unique(m["bones"][sel, k]):
                points[int(b)].append(m["pos"][sel[m["bones"][sel, k] == b]])
    out = []
    for own in points:
        if not own:
            out.append((0.0, 0.0, 0.0, -1.0))
            continue
        p = np.concatenate(own)
        centre = (p.min(0) + p.max(0)) / 2
        out.append((*map(float, centre), float(np.linalg.norm(p - centre, axis=1).max()) + 0.001))
    return out
