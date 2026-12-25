"""Borders that neighbouring pieces share, and pieces too thin for the far level: what the mesh reducer must not lose.

Every mesh is reduced alone, so a border two meshes share (two materials of one model, two neighbouring map pieces) moved
differently on each side and left holes of up to 5-20 cm with the fog behind them. Here every placed copy of every mesh is
welded in runtime space; along each shared border the vertices its shape needs (the ends, the forks and every bend past
the slack) are held in all meshes that have them, in both levels. The straight rest may still collapse, and what is left of
it moves onto the line between the held vertices, so the two sides stay closed. Free borders keep their old freedom.

The far level's absolute error is larger than a post is thick, so posts, ropes and railings folded into nothing. Long
connected pieces keep a share of their silhouette: the error is halved for the pieces that lost it, and in the end they
take the near level's own triangles.
"""
from __future__ import annotations

import numpy as np
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

WELD_M = 0.002               # vertices of different pieces this near are one point (part transforms round to about 0.1 mm)
# Per level: bends of a shared border below the first may go; borders shorter than the second on every axis stay free. The
# near level holds every rim (they carry the posts), the far one saves them: 0.1 m is about a pixel at its 24 m.
NEAR_BORDERS = (0.05, 0.0)
FAR_BORDERS = (0.1, 1.0)
STRAIGHTENED_M = 1.0         # borders at least this long have their released vertices moved onto the line
MESH_WELD_M = 0.0005         # the same inside one mesh, whose copies differ by the bone transforms' rounding only


def _clusters(points: np.ndarray, reach: float) -> np.ndarray:
    """Per point the lowest index of its cluster: points no farther than `reach` from each other, transitively."""
    order = np.lexsort(points.T)
    row = points[order]
    new = np.ones(len(points), bool)
    new[1:] = (row[1:] != row[:-1]).any(axis=1)
    first, same = order[new], np.empty(len(points), np.int64)
    same[order] = np.cumsum(new) - 1
    pairs = cKDTree(points[first]).query_pairs(reach, output_type="ndarray")
    count, label = connected_components(coo_matrix((np.ones(len(pairs), np.int8), (pairs[:, 0], pairs[:, 1])),
                                                   shape=(len(first), len(first))), directed=False)
    lowest = np.full(count, len(points), np.int64)
    np.minimum.at(lowest, label, first)
    return lowest[label][same]


def weld(positions: np.ndarray) -> np.ndarray:
    """Per vertex the lowest vertex at the same position of one mesh."""
    return _clusters(positions.astype(np.float64), MESH_WELD_M)


def border_edges(triangles: np.ndarray, welded: np.ndarray) -> np.ndarray:
    """Edges one triangle uses, between welded vertices: the open borders, without the texture charts' seams."""
    t = welded[triangles.astype(np.int64)]
    a, b = np.concatenate([t[:, 0], t[:, 1], t[:, 2]]), np.concatenate([t[:, 1], t[:, 2], t[:, 0]])
    n = len(welded)
    e, count = np.unique(np.minimum(a, b) * n + np.maximum(a, b), return_counts=True)
    e = e[count == 1]
    e = e[e // n != e % n]
    return np.stack([e // n, e % n], axis=1)


def _bends(points: np.ndarray, slack: float) -> np.ndarray:
    """Which points of an open chain its shape needs within `slack` (Douglas-Peucker); the two ends always."""
    keep = np.zeros(len(points), bool)
    keep[[0, -1]] = True
    stack = [(0, len(points) - 1)]
    while stack:
        a, b = stack.pop()
        if b - a < 2:
            continue
        p, d = points[a + 1:b] - points[a], points[b] - points[a]
        t = np.clip(p @ d / max(float(d @ d), 1e-18), 0.0, 1.0)
        off = np.linalg.norm(p - t[:, None] * d, axis=1)
        far = int(np.argmax(off))
        if off[far] > slack:
            keep[a + 1 + far] = True
            stack += [(a, a + 1 + far), (a + 1 + far, b)]
    return keep


def _extent(points: np.ndarray, edges: np.ndarray) -> np.ndarray:
    """Per point the longest side of the connected border it is on: small for the rim of a post or a nail's head."""
    n = len(points)
    _, part = connected_components(coo_matrix((np.ones(len(edges), np.int8), (edges[:, 0], edges[:, 1])), shape=(n, n)),
                                   directed=False)
    low, high = np.full((n, 3), np.inf), np.full((n, 3), -np.inf)
    np.minimum.at(low, part, points)
    np.maximum.at(high, part, points)
    return (high - low).max(axis=1)[part]


def held_points(points: np.ndarray, edges: np.ndarray, shared: np.ndarray, levels: tuple) -> list[tuple[np.ndarray, np.ndarray]]:
    """Per level (see NEAR_BORDERS) the points to hold, and the place of every point: a released one moves onto the
    straight line between the held ones around it, so the two sides agree whichever points each of them drops.
    `edges` are all border edges between `points`, `shared` marks the points two meshes have. A shared point with other
    than two border neighbours is an end or a fork; chains run between those."""
    e = np.unique(np.sort(edges, axis=1), axis=0)
    extent = _extent(points, e[shared[e].all(axis=1)])
    both = np.concatenate([e, e[:, ::-1]])
    both = both[np.lexsort((both[:, 1], both[:, 0]))]
    start = np.searchsorted(both[:, 0], np.arange(len(points) + 1))
    degree = np.diff(start)
    inner = shared & (degree == 2)
    # A point between a shared and a free neighbour ends the shared border as well.
    ends = np.zeros(len(points), bool)
    free = both[~shared[both[:, 1]]]
    ends[free[:, 0]] = True
    inner &= ~ends
    held = [shared & ~inner for _ in levels]
    placed = [points.copy() for _ in levels]
    seen = np.zeros(len(points), bool)
    neighbours = both[:, 1]

    def walk(origin: int, node: int) -> list[int]:
        chain = [origin]
        while inner[node] and not seen[node]:
            seen[node] = True
            chain.append(node)
            a, b = neighbours[start[node]], neighbours[start[node] + 1]
            origin, node = node, int(b if a == origin else a)
        chain.append(node)
        return chain

    def settle(chain: list[int]) -> None:
        nodes = np.array(chain)
        line = points[nodes]
        for mask, place, (slack, _) in zip(held, placed, levels):
            keep = np.nonzero(_bends(line, slack))[0]
            mask[nodes[keep]] = True
            for a, b in zip(keep[:-1], keep[1:]):
                if b - a > 1:
                    d = line[b] - line[a]
                    t = np.clip((line[a + 1:b] - line[a]) @ d / max(float(d @ d), 1e-18), 0.0, 1.0)
                    place[nodes[a + 1:b]] = line[a] + t[:, None] * d
    for origin in np.nonzero(shared & ~inner)[0]:
        for k in range(start[origin], start[origin + 1]):
            node = int(neighbours[k])
            if inner[node] and not seen[node]:
                settle(walk(int(origin), node))
    for node in np.nonzero(inner)[0]:  # closed borders without a fork: cut at the first point and the one farthest from it
        if seen[node]:
            continue
        seen[node] = True
        chain = walk(int(node), int(neighbours[start[node]]))
        cut = int(np.argmax(np.linalg.norm(points[chain] - points[node], axis=1)))
        settle(chain[:cut + 1])
        settle(chain[cut:])
    result = []
    for mask, place, (_, shortest) in zip(held, placed, levels):
        place[extent < STRAIGHTENED_M] = points[extent < STRAIGHTENED_M]  # a post's rim must not become a line
        result.append((mask & (extent >= shortest), place))
    return result


def shared_borders(placed: list, levels: tuple = (NEAR_BORDERS, FAR_BORDERS)) -> list[tuple[dict, list]]:
    """`placed`: (key, runtime-space positions, triangles, weld()) of every copy of every mesh that closes the view.
    Per level: key -> mask of the vertices to hold in every copy; and per copy (vertices, their places) on shared borders."""
    points, of, mesh, border = [], [], [], []
    base = 0
    for n, (_key, positions, triangles, welded) in enumerate(placed):
        used = np.unique(welded[triangles.astype(np.int64)])
        local = np.full(len(positions), -1, np.int64)
        local[used] = np.arange(len(used)) + base
        points.append(positions[used])
        of.append(local[welded])
        mesh.append(np.full(len(used), n))
        border.append(local[border_edges(triangles, welded)])
        base += len(used)
    if not base:
        return [({}, [(np.zeros(0, np.int64), np.zeros((0, 3)))] * len(placed)) for _ in levels]
    points, mesh, border = np.concatenate(points), np.concatenate(mesh), np.concatenate(border)
    node = _clusters(points, WELD_M)
    # Shared: two meshes have the point, and it lies on the border of one of them.
    first, last = np.full(base, base, np.int64), np.full(base, -1, np.int64)
    np.minimum.at(first, node, mesh)
    np.maximum.at(last, node, mesh)
    edges = node[border]
    on_border = np.zeros(base, bool)
    on_border[edges.reshape(-1)] = True
    shared = on_border & (first < last)
    result = []
    for held, place in held_points(points, edges[edges[:, 0] != edges[:, 1]], shared, levels):
        masks, places = {}, []
        for (key, positions, _t, _w), index in zip(placed, of):
            vertices = np.nonzero(index >= 0)[0]
            nodes = node[index[vertices]]
            mask = np.zeros(len(positions), bool)
            mask[vertices] = held[nodes]
            masks[key] = masks[key] | mask if key in masks else mask
            on = shared[nodes]
            places.append((vertices[on], place[nodes[on]]))
        result.append((masks, places))
    return result


# Directions a piece is looked at from: the axes and the diagonals between two of them.
_VIEWS = np.array([(1, 0, 0), (0, 1, 0), (0, 0, 1), (1, 1, 0), (1, -1, 0), (1, 0, 1), (1, 0, -1), (0, 1, 1), (0, 1, -1)], float)
_VIEWS /= np.linalg.norm(_VIEWS, axis=1, keepdims=True)
LONGER_THAN_M = 2.0          # pieces shorter than this may vanish at the far level, as before
NEAR_OUTLINE = 0.05          # share of a piece's outline area the near level keeps from each side: only what folded away ...
FAR_OUTLINE = 0.35           # ... and the far level, whose error is thicker than a post
SILHOUETTE_SIDE = 0.25       # sides that show less than this share of the largest one do not count
HALVINGS = 3                 # 0.4 m, the far level's error, comes down to 0.05 m: the near level's


class PieceReducer:
    """Reduces one mesh with its held vertices in place and without losing a long connected piece."""

    def __init__(self, mesh, welded: np.ndarray, held: np.ndarray | None = None):
        self.triangles = mesh.triangles
        self.positions = np.ascontiguousarray(mesh.positions[welded], np.float32)
        self.normals = mesh.normals
        self.held = np.zeros(len(welded), bool) if held is None else held
        t = welded[mesh.triangles.astype(np.int64)]
        n = len(welded)
        links = coo_matrix((np.ones(2 * len(t), np.int8), (np.r_[t[:, 0], t[:, 0]], np.r_[t[:, 1], t[:, 2]])), shape=(n, n))
        _, piece = connected_components(links, directed=False)
        self.piece = piece[welded]                                    # per vertex
        self.count = int(self.piece.max()) + 1 if n else 0
        used = np.unique(t)
        low, high = np.full((self.count, 3), np.inf), np.full((self.count, 3), -np.inf)
        np.minimum.at(low, self.piece[used], self.positions[used])
        np.maximum.at(high, self.piece[used], self.positions[used])
        self.size = np.max(high - low, axis=1, initial=0.0)           # 0 for the vertices no triangle uses
        self.outline = self._outline(self.triangles)

    def _outline(self, triangles: np.ndarray) -> np.ndarray:
        """Per piece and direction the summed area its triangles show."""
        p = self.positions[triangles.astype(np.int64)].astype(np.float64)
        seen = np.abs(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]) @ _VIEWS.T)
        piece = self.piece[triangles[:, 0].astype(np.int64)]
        return np.stack([np.bincount(piece, seen[:, k], self.count) for k in range(len(_VIEWS))], axis=1)

    def _lost(self, triangles: np.ndarray, kept: float) -> np.ndarray:
        """Pieces longer than LONGER_THAN_M that kept less than this share of a side."""
        side = self.outline >= SILHOUETTE_SIDE * self.outline.max(axis=1, keepdims=True)
        return (self.size > LONGER_THAN_M) & (side & (self._outline(triangles) < kept * self.outline)).any(axis=1)

    def share(self, triangles: np.ndarray) -> float:
        """How much of the whole mesh's outline these triangles show."""
        return float(self._outline(triangles).sum() / max(self.outline.sum(), 1e-12))

    def __call__(self, error_m: float, min_ratio: float, lock_border: bool, by_normals: bool = False,
                 outline_kept: float = NEAR_OUTLINE, finest: np.ndarray | None = None) -> tuple[np.ndarray, float]:
        """Triangles (indices into the mesh's vertices) within `error_m`, and the achieved error. A piece that _lost its
        outline is reduced with half the error, HALVINGS times; then it takes its triangles of `finest` (None: source)."""
        from .simplify_guard import simplify_held
        if error_m <= 0.0 or len(self.triangles) < 16:
            return self.triangles, 0.0

        def reduce(triangles, error):
            return simplify_held(self.positions, triangles, error, min_ratio, lock_border, self.held,
                                 self.normals if by_normals else None)
        (kept, achieved), error = reduce(self.triangles, error_m), error_m
        for step in range(HALVINGS + 1):
            lost = self._lost(kept, outline_kept)
            if not lost.any():
                break
            source = self.triangles if step < HALVINGS or finest is None else finest
            again = source[lost[self.piece[source[:, 0].astype(np.int64)]]]
            error /= 2.0
            if step < HALVINGS and len(again) >= 16:
                again = reduce(again, error)[0]
            kept = np.concatenate([kept[~lost[self.piece[kept[:, 0].astype(np.int64)]]], again])
        return kept, achieved
