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
