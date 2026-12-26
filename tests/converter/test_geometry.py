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
