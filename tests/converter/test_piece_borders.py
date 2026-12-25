"""Shared borders stay together and thin pieces survive the far level."""
import numpy as np
import pytest

from dsconv import coords
from dsconv import geometry as G
from dsconv import piece_borders as PB
from dsconv import simplify_guard as SG
from dsconv.flver_import import MeshData, ModelData
from dsconv.materials import classify

NEAR, FAR = 0.06, 0.4


def mesh(positions, triangles, index=0, texture="wall"):
    """Source convention: cross(p1 - p0, p2 - p0) opposes the vertex normals."""
    pos, tris = np.asarray(positions, np.float32), np.asarray(triangles, np.uint32)
    p = pos[tris.astype(np.int64)].astype(float)
    face = -np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    normals = np.zeros((len(pos), 3))
    for k in range(3):
        np.add.at(normals, tris[:, k].astype(np.int64), face)
    normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-9)
    uv = pos[:, [0, 2]] * 0.5
    return MeshData(pos, normals.astype(np.float32), np.ones((len(pos), 4), np.float32), uv, uv.copy(), uv.copy(), tris,
                    classify("M[DB][L].mtd", {"g_Diffuse": texture, "g_Lightmap": "light"}, True, 2), index)


def ground(xs, zs, height):
    """Height field over a grid, facing up."""
    pos = [(x, height(x, z), z) for z in zs for x in xs]
    n, tris = len(xs), []
    for j in range(len(zs) - 1):
        for i in range(n - 1):
            a, b, c, d = j * n + i, j * n + i + 1, (j + 1) * n + i + 1, (j + 1) * n + i
            tris += [(a, b, c), (a, c, d)]
    return pos, tris


def post(x, z, length=4.0, radius=0.1, sides=8, rings=9, base=0):
    """Open tube standing at (x, z)."""
    angle = np.arange(sides) * 2 * np.pi / sides
    pos = [(x + radius * np.cos(a), y, z + radius * np.sin(a)) for y in np.linspace(0, length, rings) for a in angle]
    tris = []
    for r in range(rings - 1):
        for s in range(sides):
            a, b = base + r * sides + s, base + r * sides + (s + 1) % sides
            tris += [(a, b, b + sides), (a, b + sides, a + sides)]
    return pos, tris


def hills(x, z):
    return 0.35 * np.sin(1.7 * x) * np.cos(1.3 * z) + 0.25 * np.sin(2.9 * z)


def reduce_one(m, held=({}, {})):
    lod0, lod1, _ = G.guarded_simplification({("model", 0): [m, 1]}, NEAR, 0.08, False, FAR, None, held)
    return lod0[("model", 0)]["tris"], lod1[("model", 0)]["tris"]


def outline(positions, tris):
    """Area seen along x, along z and along the two diagonals between them."""
    p = positions[tris.astype(np.int64)].astype(float)
    views = np.array([(1, 0, 0), (0, 0, 1), (.7071, 0, .7071), (.7071, 0, -.7071)])
    return np.abs(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]) @ views.T).sum(0) / 4


def test_thin_posts_keep_their_outline_in_both_levels():
    pos, tris = ground(np.linspace(-4, 4, 17), np.linspace(-4, 4, 17), lambda x, z: 0.0)
    posts = []
    for x in (-2.0, 0.0, 2.0):
        p, t = post(x, 0.5, base=len(pos))
        posts.append((len(pos), len(pos) + len(p)))
        pos, tris = pos + p, tris + t
    m = mesh(pos, tris)
    old = G.simplify_far(m, FAR)
    for share, reduced in zip((0.45, PB.FAR_OUTLINE), reduce_one(m)):
        for a, b in posts:
            def of(t):
                return t[(t[:, 0] >= a) & (t[:, 0] < b)]
            assert (outline(m.positions, of(reduced)) >= share * outline(m.positions, of(m.triangles))).all()
            assert len(of(reduced)) < len(of(m.triangles))  # still coarser
    a, b = posts[0]
    assert outline(m.positions, old[(old[:, 0] >= a) & (old[:, 0] < b)]).min() < 0.1  # what the plain reducer leaves


def test_a_field_of_small_blades_does_not_vanish_at_the_far_level():
    pos, tris = [], []
    for x, z, turn in np.random.default_rng(7).random((400, 3)):
        a, dx, dz = len(pos), 0.03 * np.cos(6.28 * turn), 0.03 * np.sin(6.28 * turn)
        pos += [(6 * x + s * dx, y, 6 * z + s * dz) for y in (0, 0.15, 0.3) for s in (0, 1)]
        tris += [(a, a + 1, a + 3), (a, a + 3, a + 2), (a + 2, a + 3, a + 5), (a + 2, a + 5, a + 4)]
    m = mesh(pos, tris, texture="grass")
    near, far = reduce_one(m)
    whole = outline(m.positions, m.triangles).sum()
    assert outline(m.positions, far).sum() > 0.5 * whole and len(far) < len(near)
    alone = PB.PieceReducer(m, PB.weld(m.positions))(FAR, 0.0, False)[0]
    assert outline(m.positions, alone).sum() < 0.05 * whole     # each blade by itself is smaller than the error


def border_line(positions, tris, on_line):
    """Open edges of a result whose two ends lie on the shared border."""
    e = PB.border_edges(tris, PB.weld(positions))
    return positions[e[on_line[e].all(axis=1)]].astype(float)


def distance(points, edges):
    return SG._point_segment_min(points, edges[:, 0], edges[:, 1])


def neighbours():
    """One hilly ground cut along a wavy line x = cut(z); the two sides have different meshes and share its vertices."""
    zs = np.linspace(0, 8, 65)

    def cut(z):
        return 0.6 * np.sin(1.1 * z)
    sides = []
    for sign, count in ((-1, 25), (1, 14)):
        steps = np.linspace(0, 1, count)
        pos, tris = ground(np.arange(count), zs, lambda x, z: 0.0)
        pos = np.array([(cut(z) + sign * 5 * steps[int(i)], 0, z) for i, _, z in pos])
        pos[:, 1] = hills(pos[:, 0], pos[:, 2])
        if sign < 0:
            tris = [(a, c, b) for a, b, c in tris]
        sides.append((pos, tris, np.arange(len(pos)) % count == 0))
    return sides


def check_seam(world, lines):
    for level in (0, 1):
        edges = [border_line(w.positions, (w.triangles, w.triangles_lod1)[level], line) for w, line in zip(world, lines)]
        assert all(len(e) for e in edges)
        for here, there in (edges, edges[::-1]):
            middle = np.concatenate([here[:, 0], here.mean(axis=1), here[:, 1]])
            assert distance(middle, there).max() <= 1e-3      # the same line, whichever vertices each side kept


def test_two_meshes_of_one_model_keep_their_common_border():
    (a, ta, la), (b, tb, lb) = neighbours()
    model = ModelData("m", [mesh(a, ta, 0, "earth"), mesh(b, tb, 1, "rock")])
    linear, move = coords.msb_matrix((3, 1, -2), (0, 30, 0))
    world = G.place_instances([G.Instance(0, G.F.CAT_MAP_PIECE, model, linear, move, [1])], G.MaterialRegistry(), NEAR,
                              0.08, False, {}, FAR)
    assert len(world[0].triangles) < 0.8 * len(ta) and len(world[0].triangles_lod1) < len(world[0].triangles)
    check_seam(world, (la, lb))
    again = G.place_instances([G.Instance(0, G.F.CAT_MAP_PIECE, model, linear, move, [1])], G.MaterialRegistry(), NEAR,
                              0.08, False, {}, FAR)
    assert all(np.array_equal(x.triangles, y.triangles) and np.array_equal(x.triangles_lod1, y.triangles_lod1)
               for x, y in zip(world, again))


def test_objects_keep_their_source_vertices():
    """breakable_mask finds the triangles of a prop by the vertices of its model."""
    (a, ta, _), (b, tb, _) = neighbours()
    model = ModelData("o", [mesh(a, ta, 0, "earth"), mesh(b, tb, 1, "rock")])
    linear, move = coords.msb_matrix((3, 1, -2), (0, 30, 0))
    moved = {}
    for category in (G.F.CAT_OBJECT, G.F.CAT_MAP_PIECE):
        world = G.place_instances([G.Instance(0, category, model, linear, move, [1])], G.MaterialRegistry(), NEAR, 0.08,
                                  False, {}, FAR)
        moved[category] = any(len(w.positions) != len(m.positions) or not np.array_equal(
            w.positions, coords.to_runtime_points(m.positions, linear, move).astype(np.float32))
            for w, m in zip(world, model.meshes))
    assert moved == {G.F.CAT_OBJECT: False, G.F.CAT_MAP_PIECE: True}


def test_two_neighbouring_parts_keep_their_common_border():
    (a, ta, la), (b, tb, lb) = neighbours()
    linear, move = coords.msb_matrix((40, 5, -20), (0, 75, 0))
    # The second model is authored in its own space: the part's transform brings it to the first one.
    other, shift = coords.msb_matrix((10, 0, 3), (0, -110, 0))
    b = (np.asarray(b) @ linear.T + move - shift) @ np.linalg.inv(other).T
    parts = [G.Instance(0, G.F.CAT_MAP_PIECE, ModelData("one", [mesh(a, ta)]), linear, move, [1]),
             G.Instance(1, G.F.CAT_MAP_PIECE, ModelData("two", [mesh(b, tb)]), other, shift, [2])]
    world = G.place_instances(parts, G.MaterialRegistry(), NEAR, 0.08, False, {}, FAR)
    check_seam(world, (la, lb))


def test_straight_borders_are_released_and_bends_forks_and_ends_held():
    #  a straight run with a bend at 3 and a fork at 5; 6 and 7 are not shared
    points = np.array([(0, 0, 0), (1, 0, 0), (2, 0, 0), (3, 0, 0), (3, 0, 1), (3, 0, 2), (4, 0, 2), (3, 0, 3)], float)
    edges = np.array([(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 6), (5, 7)])
    shared = np.array([1, 1, 1, 1, 1, 1, 0, 0], bool)
    (all_, line), (long_only, _) = PB.held_points(points, edges, shared, ((0.05, 0.0), (0.05, 5.0)))
    assert np.nonzero(all_)[0].tolist() == [0, 3, 5]
    assert not long_only.any()                       # the whole border is shorter than 5 m
    ring = np.array([(np.cos(a), 0, np.sin(a)) for a in np.arange(24) * np.pi / 12])
    loop = np.array([(i, (i + 1) % 24) for i in range(24)])
    assert np.array_equal(line, points)              # they were on the line already
    bent = points + np.array([(0, 0, 0), (0, 0.03, 0), (0, 0.02, 0)] + [(0, 0, 0)] * 5)
    (kept, line), = PB.held_points(bent, edges, shared, ((0.05, 0.0),))
    assert np.nonzero(kept)[0].tolist() == [0, 3, 5] and np.allclose(line[:, 1], 0) and np.array_equal(line[kept], bent[kept])
    (held, line), = PB.held_points(ring, loop, np.ones(24, bool), ((0.05, 0.0),))
    assert 8 <= held.sum() <= 16
    assert np.abs(np.linalg.norm(line - ring, axis=1)).max() <= 0.05 and np.array_equal(line[held], ring[held])
    (_, line), = PB.held_points(ring * 0.04, loop, np.ones(24, bool), ((0.05, 0.0),))
    assert np.array_equal(line, ring * 0.04)         # a thin post's rim stays round


def test_boundary_distance_equals_the_plain_one():
    rng = np.random.default_rng(5)
    for count, reach in ((900, 0.3), (400, 6.0), (1, 2.0), (7, 40.0)):
        a = rng.random((count, 3)) * 20
        b = a + rng.normal(size=(count, 3)) * reach * rng.random((count, 1)) ** 4
        p = a[rng.integers(0, count, 300)] + rng.normal(size=(300, 3)) * 0.3
        t = np.clip(((p[:, None] - a) * (b - a)).sum(2) / np.maximum(((b - a) ** 2).sum(1), 1e-30), 0, 1)
        plain = np.linalg.norm(p[:, None] - (a + t[..., None] * (b - a)), axis=2).min(1)
        assert np.allclose(SG._point_segment_min(p, a, b), plain, rtol=0, atol=1e-12)


@pytest.mark.parametrize("size", [3.0, 15.9, 31.0])
def test_chunks_round_a_common_point_to_the_same_place(size):
    rng = np.random.default_rng(2)
    corner = np.array([-412.3371, -236.0918, 77.7713])
    points = corner + rng.random((200, 3)) * 0.5
    decoded = []
    for low in (corner - (size, 0.1, 2.0), corner - (0.2, size, size)):
        high = np.maximum(low + size, corner + 0.5)
        scale, offset = G._position_grid(low, high)
        q = np.rint((points - offset) / scale)
        assert np.abs(np.rint((np.stack([low, high]) - offset) / scale)).max() <= 32767
        decoded.append((q.astype(np.float32) * scale.astype(np.float32) + offset.astype(np.float32)))
    assert np.array_equal(*decoded)
    assert np.abs(decoded[0] - points).max() <= G.POSITION_STEP
