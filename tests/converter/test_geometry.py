"""Geometry processing: quantisation, batching limits, merging, UV handling, markers."""
import numpy as np

from dsconv import formats as F
from dsconv import geometry as G


def _grid_mesh(n, material=0, vf=F.VF_LIGHTMAP, offset=(0.0, 0.0, 0.0), part=0):
    """n x n quad grid (2 * (n-1)^2 triangles) with distinct UVs, CCW up."""
    xs, zs = np.meshgrid(np.arange(n, dtype=np.float32), np.arange(n, dtype=np.float32))
    pos = np.column_stack([xs.ravel(), np.zeros(n * n, np.float32), zs.ravel()]) + np.array(offset, np.float32)
    idx = np.arange(n * n).reshape(n, n)
    a, b, c, d = idx[:-1, :-1].ravel(), idx[:-1, 1:].ravel(), idx[1:, 1:].ravel(), idx[1:, :-1].ravel()
    tris = np.concatenate([np.column_stack([a, d, c]), np.column_stack([a, c, b])]).astype(np.int64)
    uv = [pos[:, [0, 2]] * 0.25, pos[:, [0, 2]] * 0.01, pos[:, [0, 2]] * 0.5]
    return G.WorldMesh(pos, np.tile([0, 1, 0], (n * n, 1)).astype(np.float32),
                       np.ones((n * n, 4), np.float32), [u.astype(np.float32) for u in uv], tris, material, vf,
                       part, F.CAT_MAP_PIECE, [1, 0, 0, 0])


def _vbytes(batch):
    return batch.group.vertex_bytes if batch.group is not None else batch.vertex_bytes


def _decode(batch, chunk):
    stride = F.VERTEX_STRIDE[batch.vertex_format]
    q = np.frombuffer(_vbytes(batch), dtype="<i2").reshape(batch.vertex_count, stride // 2)
    pos = q[:, :3].astype(np.float64) * chunk.dq_scale + chunk.dq_offset
    idx = np.frombuffer(batch.index_bytes, dtype="<u2").reshape(-1, 3)
    return pos, idx, q


def test_quantisation_error_below_one_step():
    m = _grid_mesh(20)
    cells = G.build_cells([m], 1000.0)
    ch = cells[0].chunks[0]
    for b in ch.batches:
        pos, idx, _ = _decode(b, ch)
        assert idx.max() < b.vertex_count
        # every decoded triangle exists in the source within half a quantisation step
        src = {tuple(np.round(p, 3)) for p in m.positions}
        for p in pos:
            assert np.all(np.abs(p - np.round(p)) <= ch.dq_scale * 0.51 + 1e-6)
            assert tuple(np.round(np.round(p), 3)) in src


def test_triangles_preserved_and_ccw_kept():
    m = _grid_mesh(10)
    ch = G.build_cells([m], 1000.0)[0].chunks[0]
    total = sum(b.index_count // 3 for b in ch.batches)
    assert total == len(m.triangles) == ch.triangles
    for b in ch.batches:
        pos, idx, _ = _decode(b, ch)
        n = np.cross(pos[idx[:, 1]] - pos[idx[:, 0]], pos[idx[:, 2]] - pos[idx[:, 0]])
        assert np.all(n[:, 1] > 0), "winding must survive vertex-cache reordering"


def test_batches_split_at_16bit_limit():
    m = _grid_mesh(300)  # 90000 vertices > 65535
    ch = G.build_cells([m], 1e6)[0].chunks[0]
    assert len(ch.batches) >= 2
    assert all(b.vertex_count <= 0xFFFF for b in ch.batches)
    assert sum(b.index_count // 3 for b in ch.batches) == len(m.triangles)


def test_same_material_meshes_share_one_batch_per_chunk():
    a = _grid_mesh(5, offset=(0, 0, 0), part=0)
    b = _grid_mesh(5, offset=(5, 0, 0), part=1)
    cells = G.build_cells([a, b], 1000.0)
    chunks = [ch for c in cells for ch in c.chunks]
    assert len(chunks) == 1 and len(chunks[0].batches) == 1  # same draw groups + material -> merged


def test_event_object_visibility_owner_survives_batching_and_both_lods():
    wall=_grid_mesh(5,part=7);neighbor=_grid_mesh(5,offset=(5,0,0),part=8)
    wall.category=neighbor.category=F.CAT_OBJECT
    wall.visibility_owner=7  # source MSB entity: independently hidden after destruction
    wall.triangles_lod1=wall.triangles.copy();neighbor.triangles_lod1=neighbor.triangles.copy()
    chunks=[ch for c in G.build_cells([wall,neighbor],1000) for ch in c.chunks]
    assert len(chunks)==2
    remaining=[ch for ch in chunks if ch.part!=7]  # existing runtime's part visibility filter
    assert len(remaining)==1 and remaining[0].part==8
    assert remaining[0].triangles==remaining[0].lod1_triangles==len(neighbor.triangles)
    assert sum(ch.triangles for ch in chunks)==len(wall.triangles)+len(neighbor.triangles)


def test_cells_split_by_centroid():
    m = _grid_mesh(40)  # spans 0..39 m
    cells = G.build_cells([m], 16.0)
    assert len(cells) == 9
    assert sum(ch.triangles for c in cells for ch in c.chunks) == len(m.triangles)


def test_uv_scale_covers_large_tiling():
    m = _grid_mesh(4)
    m.uv[0] = m.uv[0] * 40.0  # UVs up to 120: needs a coarser scale than 1/4096
    ch = G.build_cells([m], 1000.0)[0].chunks[0]
    b = ch.batches[0]
    _, _, q = _decode(b, ch)
    tc0 = q[:, 8:10].astype(np.float64) * b.uv_scale[0]
    assert np.abs(q[:, 8:10]).max() <= 32767
    assert np.allclose(np.sort(tc0[:, 0]), np.sort((m.uv[0][:, 0])), atol=b.uv_scale[0])


def test_blend2_vertex_format_has_third_uv():
    m = _grid_mesh(4, vf=F.VF_BLEND2)
    b = G.build_cells([m], 1000.0)[0].chunks[0].batches[0]
    assert len(_vbytes(b)) == b.vertex_count * 28


def test_marker_box_faces_outward():
    v, n, c, t = G.make_marker_mesh(np.zeros(3, np.float32), (1, 2, 1), (255, 0, 0))
    centre = v.mean(axis=0)
    a, b, cc = v[t[:, 0]], v[t[:, 1]], v[t[:, 2]]
    geo = np.cross(b - a, cc - a)
    outward = (a + b + cc) / 3 - centre
    assert np.all((geo * outward).sum(1) > 0)


def test_simplify_respects_absolute_error():
    from dsconv.flver_import import MeshData
    from dsconv.materials import MeshMaterialInfo
    m = _grid_mesh(30)  # flat plane: collapses heavily without exceeding the error
    md = MeshData(m.positions, m.normals, m.colors, *m.uv, m.triangles.astype(np.uint32), MeshMaterialInfo(None), 0)
    tris, err = G.simplify_mesh(md, 0.01, 0.01, lock_border=True)
    assert len(tris) < len(m.triangles)
    assert err <= 0.01 + 1e-6


def test_batches_of_a_chunk_share_vertex_groups():
    a = _grid_mesh(6, material=0)
    b = _grid_mesh(6, material=1, offset=(0.0, 1.0, 0.0))
    ch = G.build_cells([a, b], 1000.0)[0].chunks[0]
    assert len(ch.batches) == 2
    assert ch.batches[0].group is ch.batches[1].group  # one attribute-buffer setup for both draws
    for bt in ch.batches:
        pos, idx, _ = _decode(bt, ch)
        assert idx.max() < bt.vertex_count
    # each batch still addresses only its own vertices
    i0 = np.frombuffer(ch.batches[0].index_bytes, "<u2")
    i1 = np.frombuffer(ch.batches[1].index_bytes, "<u2")
    assert i0.max() < i1.min()


def _chunk_bytes(ch, lod):
    batches = ch.batches if lod == 0 else ch.lod1_batches
    groups = {id(b.group) if b.group is not None else id(b): len(_vbytes(b)) for b in batches}
    return sum(groups.values()) + sum(len(b.index_bytes) for b in batches)


def test_chunk_cap_splits_without_changing_triangles():
    m = _grid_mesh(60)
    m.triangles_lod1 = m.triangles[::2]
    whole = G.build_cells([m], 1e6)[0].chunks
    assert len(whole) == 1
    cap = max(_chunk_bytes(whole[0], 0), _chunk_bytes(whole[0], 1)) // 3
    chunks = G.build_cells([m], 1e6, max_chunk_bytes=cap)[0].chunks
    assert len(chunks) > 3 and all(_chunk_bytes(ch, lod) <= cap for ch in chunks for lod in (0, 1))
    assert sum(ch.triangles for ch in chunks) == len(m.triangles)
    assert sum(ch.lod1_triangles for ch in chunks) == len(m.triangles_lod1)
    assert {(ch.part, tuple(ch.draw_groups), ch.category) for ch in chunks} == \
        {(whole[0].part, tuple(whole[0].draw_groups), whole[0].category)}

    def soup(chunks_):  # grid coordinates are whole metres: rounding undoes the quantisation
        out = []
        for ch in chunks_:
            for b in ch.batches:
                pos, idx, _ = _decode(b, ch)
                out += [tuple(sorted(tuple(np.round(p).astype(int)) for p in pos[t])) for t in idx]
        return sorted(out)
    assert soup(chunks) == soup(whole)


def test_chunk_cap_leaves_smaller_chunks_alone():
    m = _grid_mesh(40)
    a, b = G.build_cells([m], 16.0), G.build_cells([m], 16.0, max_chunk_bytes=1 << 20)
    assert [[x.index_bytes for ch in c.chunks for x in ch.batches] for c in a] == \
        [[x.index_bytes for ch in c.chunks for x in ch.batches] for c in b]


def test_few_triangles_of_a_material_join_the_neighbouring_draw():
    floor = _grid_mesh(9, material=0)                                       # cell (0, 0)
    beyond = _grid_mesh(9, material=0, offset=(17, 0, 0))                   # cell (1, 0): a draw of its own
    wall = _grid_mesh(9, material=1, offset=(2, 1, 2))                      # cell (0, 0)
    scrap = _grid_mesh(2, material=1, offset=(17, 1, 2))                    # 2 triangles of the wall in cell (1, 0)
    glass = _grid_mesh(9, material=2, offset=(2, 2, 2))
    shard = _grid_mesh(2, material=2, offset=(17, 2, 2))                    # blended: stays where it is sorted
    far = _grid_mesh(2, material=1, offset=(60, 1, 2))                      # no neighbour draws it
    meshes = [floor, beyond, wall, scrap, glass, shard, far]

    def draws(cells):
        return {(c.gx, b.material): b.index_count if hasattr(b, "index_count") else len(b.index_bytes) // 2
                for c in cells for ch in c.chunks for b in ch.batches}
    apart, together = draws(G.build_cells(meshes, 16.0)), draws(G.build_cells(meshes, 16.0, 0, 32, lambda m: m != 2))
    assert (1, 1) in apart and (1, 1) not in together and together[0, 1] == apart[0, 1] + apart[1, 1]
    assert {k: v for k, v in apart.items() if k not in ((0, 1), (1, 1))} == {k: v for k, v in together.items() if k != (0, 1)}
    chunk = next(ch for c in G.build_cells(meshes, 16.0, 0, 32) for ch in c.chunks if c.gx == 0)
    assert chunk.aabb_max[0] == 18


def test_a_large_piece_keeps_what_lies_near_walkable_ground():
    from dsconv import formats as F, geometry as G
    side = np.arange(0, 701, 10, np.float32)
    points = np.array([(x, 0.0, z) for x in side for z in side], np.float32)
    n = len(side)
    tris = np.array([t for i in range(n - 1) for j in range(n - 1) for a in [i * n + j]
                     for t in ((a, a + 1, a + n), (a + 1, a + n + 1, a + n))], np.int64)

    def piece(material):
        return G.WorldMesh(points, np.zeros_like(points), np.zeros((len(points), 4), np.uint8), [], tris, material, 0, 5,
                           F.CAT_MAP_PIECE, [1, 0, 0, 0])
    nav = np.array([(0, 1, 0), (10, 1, 0), (0, 1, 10)], np.float32)
    meshes = [piece(0), piece(1)]
    G.classify_background(meshes, points.min(0), points.max(0))
    assert all(m.category == F.CAT_BACKGROUND for m in meshes)
    out = G.split_near_scenery(meshes, nav, [((0, 1, 2), (0, 0, 0), 0, 0)], ["A14_lava", "A10_cloud"].__getitem__)
    assert [(m.material, m.category) for m in out] == [(0, F.CAT_MAP_PIECE), (0, F.CAT_BACKGROUND), (1, F.CAT_BACKGROUND)]
    near, far, sky = out
    assert len(sky.triangles) == len(tris)
    assert sorted(map(tuple, np.concatenate([near.triangles, far.triangles]))) == sorted(map(tuple, tris))
    assert points[near.triangles].min(1).max() <= G.NEAR_SCENERY_M + 10 and 0 < len(near.triangles) < 60
    assert G.split_near_scenery(meshes, nav[:0], [], str) is meshes


def test_near_scenery_whose_far_triangles_are_too_wide_keeps_its_own():
    """The far level of a flat lava field is a few huge triangles. They stay background, which shows its near level around
    the player: the part near walkable ground would have no far level at all."""
    from dataclasses import replace
    from dsconv import formats as F, geometry as G
    side = np.arange(0, 701, 10, np.float32)
    points = np.array([(x, 0.0, z) for x in side for z in side], np.float32)
    n = len(side)
    tris = np.array([t for i in range(n - 1) for j in range(n - 1) for a in [i * n + j]
                     for t in ((a, a + 1, a + n), (a + 1, a + n + 1, a + n))], np.int64)
    huge = np.array([(0, n - 1, n * (n - 1)), (n - 1, n * n - 1, n * (n - 1))], np.int64)
    field = G.WorldMesh(points, np.zeros_like(points), np.zeros((len(points), 4), np.uint8), [], tris, 0, 0, 5,
                        F.CAT_BACKGROUND, [1, 0, 0, 0], triangles_lod1=huge)
    nav = np.array([(0, 1, 0), (10, 1, 0), (0, 1, 10)], np.float32)
    split = lambda m: G.split_near_scenery([m], nav, [((0, 1, 2), (0, 0, 0), 0, 0)], lambda material: "A14_lava")
    near, far = split(field)
    assert sorted(map(tuple, near.triangles_lod1)) == sorted(map(tuple, near.triangles))
    assert len(far.triangles_lod1) == 2
    # Also where the near level has a wide triangle too.
    near, far = split(replace(field, triangles=np.concatenate([tris, [(0, 40, 40 * n)]])))
    assert len(near.triangles_lod1) == len(near.triangles) > 0
    # A far level of its own that fits stays as it is.
    coarse = np.array([t for i in range(0, n - 1, 2) for j in range(0, n - 1, 2) for a in [i * n + j]
                       for t in ((a, a + 2, a + 2 * n), (a + 2, a + 2 * n + 2, a + 2 * n))], np.int64)
    near, far = split(replace(field, triangles_lod1=coarse))
    assert len(near.triangles_lod1) < len(near.triangles)


def _far_floor():
    """A floor of 32 x 16 m over two cells. Near level: metre squares. Far level: two triangles, one per cell."""
    m = _grid_mesh(33)
    m.triangles = m.triangles[(m.positions[m.triangles][:, :, 2] <= 16).all(1)]
    corner = {tuple(p): i for i, p in enumerate(m.positions[:, [0, 2]].round().astype(int).tolist())}
    a, b, c, d = (corner[q] for q in ((0, 0), (32, 0), (32, 16), (0, 16)))
    one = m.triangles[0]
    e = m.positions[one]
    up = np.cross(e[1] - e[0], e[2] - e[0])[1] > 0
    m.triangles_lod1 = np.array([(a, c, b), (a, d, c)] if up else [(a, b, c), (a, c, d)], m.triangles.dtype)
    return m


def _covered(cells, far_cells, x, z):
    for c in cells:
        for ch in c.chunks:
            for b in ch.lod1_batches if c.gx in far_cells else ch.batches:
                pos, idx, _ = _decode(b, ch)
                t = pos[idx][:, :, [0, 2]]
                side = np.stack([(u * (np.array([x, z]) - a)[:, ::-1] * (1, -1)).sum(1)
                                 for a, u in ((t[:, k], t[:, (k + 1) % 3] - t[:, k]) for k in range(3))], 1)
                if ((side >= -1e-6).all(1) | (side <= 1e-6).all(1)).any():
                    return True
    return False


def test_a_floor_has_no_gap_between_a_near_and_a_far_cell():
    cells = G.build_cells([_far_floor()], 16.0)
    assert {c.gx for c in cells} == {0, 1}
    points = [(x + .3, z + .6) for x in range(32) for z in range(16)]
    for far in ((), (0,), (1,), (0, 1)):
        assert [p for p in points if not _covered(cells, far, *p)] == []


def test_blended_far_triangles_are_not_doubled():
    cells = G.build_cells([_far_floor()], 16.0, movable=lambda material: False)
    assert sum(ch.lod1_triangles for c in cells for ch in c.chunks) == 2


def test_a_narrow_wedge_between_two_cells_is_covered_too():
    """The far level's cut leaves the near one by 4 cm at one end: a wedge no coarse sample hits."""
    m = _far_floor()
    corner = {tuple(p): i for i, p in enumerate(m.positions[:, [0, 2]].round().astype(int).tolist())}
    extra = len(m.positions)
    m.positions = np.vstack([m.positions, np.array([[16.04, 0, 16]], np.float32)])
    m.normals, m.colors = (np.vstack([a, a[:1]]) for a in (m.normals, m.colors))
    m.uv = [np.vstack([a, a[:1]]) for a in m.uv]
    a, b, c, d, low = (corner[q] for q in ((0, 0), (32, 0), (32, 16), (0, 16), (16, 0)))
    m.triangles_lod1 = np.array([(a, d, extra), (a, extra, low), (low, extra, c), (low, c, b)], m.triangles.dtype)
    cells = G.build_cells([m], 16.0)
    points = [(16 + dx, 15.99) for dx in (-.05, .01, .02, .03)] + [(16.015, z + .5) for z in range(8, 16)]
    for far in ((0,), (1,)):
        assert [p for p in points if not _covered(cells, far, *p)] == []


def test_a_gap_is_covered_by_a_far_triangle_that_lies_higher():
    """The neighbour's far floor passes 15 cm above the gap, farther than the chunk's own far edge beside it."""
    m = _far_floor()
    corner = {tuple(p): i for i, p in enumerate(m.positions[:, [0, 2]].round().astype(int).tolist())}
    n = len(m.positions)
    m.positions = np.vstack([m.positions, np.array([[16.1, .15, 0], [16.1, .15, 16], [0, .15, 0], [0, .15, 16],
                                                    [16.1, 0, 0], [16.1, 0, 16]], np.float32)])
    m.normals, m.colors = (np.vstack([a, np.repeat(a[:1], 6, 0)]) for a in (m.normals, m.colors))
    m.uv = [np.vstack([a, np.repeat(a[:1], 6, 0)]) for a in m.uv]
    b, c = corner[32, 0], corner[32, 16]
    m.triangles_lod1 = np.array([(n + 2, n + 3, n + 1), (n + 2, n + 1, n), (n + 4, n + 5, c), (n + 4, c, b)], m.triangles.dtype)
    cells = G.build_cells([m], 16.0)
    points = [(16.05, z + .5) for z in range(16)]
    assert [p for p in points if not _covered(cells, (1,), *p)] == []


def test_a_far_floor_that_lies_higher_still_meets_the_near_one():
    """The far floor covers the near one 15 cm above it: without a skirt one sees through under its edge at x = 16."""
    m = _far_floor()
    n = len(m.positions)
    m.positions = np.vstack([m.positions, m.positions[m.triangles_lod1].reshape(-1, 3) + np.array([0, .15, 0], np.float32)])
    m.normals, m.colors = (np.vstack([a, np.repeat(a[:1], 6, 0)]) for a in (m.normals, m.colors))
    m.uv = [np.vstack([a, np.repeat(a[:1], 6, 0)]) for a in m.uv]
    m.triangles_lod1 = np.arange(n, n + 6).reshape(2, 3).astype(m.triangles.dtype)
    cells = G.build_cells([m], 16.0)
    for c in cells:
        t = np.concatenate([pos[idx] for ch in c.chunks for b in ch.lod1_batches for pos, idx, _ in [_decode(b, ch)]])
        edge = (np.abs(t[:, :, 0] - 16) < 1e-2) & (np.abs(t[:, :, 1]) < 1e-2)
        along = t[edge.sum(1) == 2][:, :, 2][edge[edge.sum(1) == 2]].reshape(-1, 2)
        assert sorted(along.min(1).round().astype(int).tolist()) == list(range(16))
        assert len(t) < 40  # the skirt alone, not the whole near floor


def test_a_far_triangle_near_a_border_but_out_of_reach_covers_nothing():
    """Two grids tell what is around, and one may find a neighbour some metres away that the other does not."""
    size = np.array([[0, 0, 0], [.2, 0, 0], [0, 0, .2]])
    near, far_home, rim = np.array([size, size + [3, 0, 3]]), np.array([1]), np.ones((2, 3), bool)
    for away in np.arange(1.0, 4.0, .1):
        for way in ([1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]):
            assert G._neighbours_covers(near, np.array([0, 0]), rim, size[None] + away * np.array(way), far_home) == {}


def test_a_long_far_triangle_is_cut_to_the_part_its_neighbour_needs():
    """The runtime picks the level by the distance to a chunk's box: a borrowed triangle must not carry it away."""
    m = _far_floor()
    corner = {tuple(p): i for i, p in enumerate(m.positions[:, [0, 2]].round().astype(int).tolist())}
    a, b, c, d, e, f = (corner[q] for q in ((0, 0), (15, 0), (15, 16), (0, 16), (32, 0), (32, 16)))
    m.triangles_lod1 = np.array([(a, d, c), (a, c, b), (b, c, f), (b, f, e)], m.triangles.dtype)
    m.uv = [m.positions[:, [0, 2]] / 8 for _ in m.uv]
    m.colors = np.column_stack([m.positions[:, 0] / 32, m.positions[:, 2] / 32, m.colors[:, 2:]]).astype(np.float32)
    cells = G.build_cells([m], 16.0)
    left, right = (next(c for c in cells if c.gx == gx) for gx in (0, 1))
    assert max(ch.aabb_max[0] for ch in left.chunks) < 18
    points = [(x + .3, z + .6) for x in range(32) for z in range(16)]
    for far in ((), (0,), (1,), (0, 1)):
        assert [p for p in points if not _covered(cells, far, *p)] == []
    # The cut part looks as it did: its texture coordinates and colours follow the place.
    for ch in left.chunks:
        for batch in ch.lod1_batches:
            pos, idx, raw = _decode(batch, ch)
            assert np.abs(raw[:, 8:10] * batch.uv_scale[0] - pos[:, [0, 2]] / 8).max() < 2e-2
            colour = raw[:, 6].view(np.uint16)
            assert np.abs(np.column_stack([colour & 255, colour >> 8]) / 255 - pos[:, [0, 2]] / 32).max() < 2e-2
