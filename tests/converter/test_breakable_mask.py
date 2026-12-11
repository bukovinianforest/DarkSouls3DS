"""Mask runs of breakable props inside scene blobs: exact triangles, no overlap, neighbours untouched."""
import os
from pathlib import Path

import numpy as np
import pytest

from dsconv import breakable_mask as M
from dsconv import breakables as B
from dsconv import collision as C
from dsconv import formats as F
from dsconv import geometry as G
from dsconv import textures as T
from dsconv.lod1_guard import batch_geometry
from dsconv.pipeline import write_scene
from make_fixture import box_mesh

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT / 'content/Dark Souls Remastered'))


def entry(x):
    return B.BreakableEntry('o0001', -1, 1000, 1, 0, 2, 0, [x, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0],
                            [0.0, 0.5, 0.0], [0.5, 0.5, 0.5])


def prop_mesh(x, material=0):
    return box_mesh((x, 0, 0), (1, 1, 1), material, 0, [1, 0, 0, 0], category=F.CAT_OBJECT)


def merged_vertices(mesh):
    return np.unique(mesh.positions, axis=0).astype(np.float64)


def build_scene(tmp_path, xs=(0.0, 1.02), shuffle=True):
    """Props of one material in one chunk and batch; the triangles are shuffled across props."""
    meshes = [prop_mesh(x) for x in xs]
    for m in meshes:
        m.triangles_lod1 = m.triangles[::2].copy()
    cells = G.build_cells(meshes, 16.0)
    tex = [T.TextureResult('wall', 'wall', 64, 64, F.GPU_ETC1, 4, False, F.TEX_DIFFUSE, 2720, False)]
    materials = [(0, 1, F.NO_TEXTURE, F.MAT_LIGHTMAP, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, 1.0, 'prop')]
    coll = C.CollisionData()
    coll.vertices = np.zeros((3, 3), np.float32)
    coll.triangles = np.array([[0, 1, 2]], np.uint32)
    coll.tri_part = np.zeros(1, np.uint16)
    coll.tri_material = np.zeros(1, np.uint8)
    coll.tri_flags = np.zeros(1, np.uint8)
    coll.parts = [C.CollisionPart('h0000B0', [1, 0, 0, 0], [0] * 4, 10, np.zeros(3), np.ones(3))]
    coll.nav_vertices = coll.vertices.copy()
    coll.nav_triangles = []
    path = tmp_path / 'scene.dsm'
    write_scene(path, 'm99_00_00_00', 'fixture', cells, materials, tex, [10], [np.array([[0, .2, 0, .3]] * 3)],
                [('m0000B0', F.PART_MAP_PIECE, (0, 0, 0), (0, 0, 0), -1)], [], coll, 16.0, 24,
                (0.4, 0.4, 0.45), 20.0)
    data = bytearray(path.read_bytes())
    if shuffle:
        scene = F.read_container(bytes(data), F.SCENE_MAGIC, F.SCENE_VERSION)
        cell_rows, batch_rows = scene.section('CELL', F.CELL), scene.section('BTCH', F.BATCH)
        rng = np.random.default_rng(7)
        for chunk in scene.section('CHNK', F.CHUNK):
            for lod, (first, count) in enumerate(((chunk[17], chunk[18]), (chunk[23], chunk[24]))):
                for b in batch_rows[first:first + count]:
                    off = cell_rows[chunk[16]][3 + lod] + b[5]
                    tri = np.frombuffer(bytes(data[off:off + b[6] * 2]), '<u2').reshape(-1, 3)
                    data[off:off + b[6] * 2] = tri[rng.permutation(len(tri))].tobytes()
    return bytes(data)


def triangles_of(scene_bytes, lod=0):
    """{(batch, triangle number): vertex positions (3, 3)} of every triangle of the scene's LOD."""
    scene = F.read_container(scene_bytes, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks, batches = scene.section('CELL', F.CELL), scene.section('CHNK', F.CHUNK), scene.section('BTCH', F.BATCH)
    out = {}
    for ch in chunks:
        first, count = (ch[17], ch[18]) if lod == 0 else (ch[23], ch[24])
        for bi in range(first, first + count):
            pos, idx = batch_geometry(scene_bytes, cells[ch[16]][3 + lod], batches[bi], np.array(ch[6:9]), np.array(ch[9:12]))
            for t, tri in enumerate(idx):
                out[(bi, t)] = pos[tri]
    return out


def tris_of_runs(runs, who):
    return {(r.batch, i // 3) for r in runs if r.breakable == who
            for i in range(r.first_index, r.first_index + r.index_count, 3)}


def truth(scene_bytes, prop_x, lod=0):
    return {k for k, v in triangles_of(scene_bytes, lod).items() if np.all(np.abs(v[:, 0] - prop_x) <= 0.5 + 1e-3)
            and (v[:, 0].min() > prop_x - 0.51 and v[:, 0].max() < prop_x + 0.51)}


@pytest.fixture
def two_props(tmp_path):
    scene = build_scene(tmp_path)
    entries = [entry(0.0), entry(1.02)]
    verts = {i: merged_vertices(prop_mesh(e.position[0])) for i, e in enumerate(entries)}
    runs, report = M.find_runs(scene, entries, verts)
    return scene, entries, runs, report


def test_runs_cover_exactly_the_prop(two_props):
    scene, _, runs, _ = two_props
    for who, x in enumerate((0.0, 1.02)):
        # both LODs: batches of LOD1 are separate records, so a batch number identifies the LOD
        expected = truth(scene, x, 0)
        found = tris_of_runs(runs, who)
        lod0 = {k for k in found if k in triangles_of(scene, 0)}
        assert lod0 == expected and len(expected) == 12
        lod1 = {k for k in found if k in triangles_of(scene, 1)}
        assert lod1 == truth(scene, x, 1) and len(lod1) == 6


def test_props_are_interleaved_in_the_fixture(two_props):
    _, _, runs, _ = two_props
    assert sum(r.breakable == 0 for r in runs) > 1     # the shuffle splits each prop into several runs


def test_runs_never_overlap(two_props):
    _, _, runs, _ = two_props
    seen = set()
    for r in runs:
        mine = {(r.batch, i // 3) for i in range(r.first_index, r.first_index + r.index_count, 3)}
        assert not mine & seen
        seen |= mine
    assert all(r.index_count % 3 == 0 and r.first_index % 3 == 0 and 0 < r.index_count <= 65535 for r in runs)


def test_neighbour_untouched(two_props):
    _, _, runs, _ = two_props
    assert not tris_of_runs(runs, 0) & tris_of_runs(runs, 1)


def test_runs_sorted_and_report(two_props):
    _, _, runs, report = two_props
    assert runs == sorted(runs, key=lambda r: (r.breakable, r.cell, r.batch, r.first_index))
    for who in (0, 1):
        assert (report[who]['lod0_tris'], report[who]['lod1_tris'], report[who]['adjacent_copies']) == (12, 6, 0)
        assert report[who]['shared_tris'] == 0


def test_coincident_props_each_get_their_own_copy(tmp_path):
    scene = build_scene(tmp_path, xs=(0.0, 0.0))
    entries = [entry(0.0), entry(0.0)]
    verts = {i: merged_vertices(prop_mesh(0.0)) for i in (0, 1)}
    runs, report = M.find_runs(scene, entries, verts)
    a, b = tris_of_runs(runs, 0), tris_of_runs(runs, 1)
    assert not a & b and len(a) == len(b) == 18          # 12 LOD0 + 6 LOD1 triangles each
    assert report[0]['shared_tris'] > 0 and report[0]['unresolved_tris'] == 0


def test_leftover_copies_go_to_the_first_claimant(tmp_path):
    scene = build_scene(tmp_path, xs=(0.0, 0.0, 0.0))        # three copies, two claimants
    entries = [entry(0.0), entry(0.0)]
    verts = {i: merged_vertices(prop_mesh(0.0)) for i in (0, 1)}
    runs, report = M.find_runs(scene, entries, verts)
    assert (report[0]['lod0_tris'], report[1]['lod0_tris']) == (24, 12)
    assert not tris_of_runs(runs, 0) & tris_of_runs(runs, 1)
    assert report[0]['unresolved_tris'] == report[1]['unresolved_tris'] == 0


def test_single_copy_goes_to_the_superset_prop(tmp_path):
    scene = build_scene(tmp_path, xs=(0.0,))                  # one copy, two claimants
    full = merged_vertices(prop_mesh(0.0))
    superset = np.concatenate([full, [[0.0, 0.5, 0.0]]])      # the model with more vertices
    entries = [entry(0.0), entry(0.0)]
    runs, report = M.find_runs(scene, entries, {0: full, 1: superset})
    assert (report[1]['lod0_tris'], report[1]['lod1_tris']) == (12, 6)
    assert (report[0]['lod0_tris'], report[0]['lod1_tris']) == (0, 0) and tris_of_runs(runs, 0) == set()
    assert report[0]['unresolved_tris'] == 18 and report[1]['unresolved_tris'] == 0
    assert report[0]['vertex_lod0_tris'] == 12            # it matched by vertices; the copy went to the superset


def test_mask_box_is_the_mesh_bounds_not_physics(tmp_path):
    scene = build_scene(tmp_path)
    tiny = B.BreakableEntry('o0001', -1, 1000, 1, 0, 2, 0, [0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0],
                            [0.0, 0.5, 0.0], [0.05, 0.05, 0.05])       # physics far smaller than the mesh
    runs, report = M.find_runs(scene, [tiny], {0: merged_vertices(prop_mesh(0.0))})
    assert report[0]['lod0_tris'] == 12 and report[0]['lod0_tris'] == report[0]['vertex_lod0_tris']


def test_absent_prop_finds_nothing(tmp_path):
    scene = build_scene(tmp_path)
    far = entry(300.0)
    runs, report = M.find_runs(scene, [far], {0: merged_vertices(prop_mesh(300.0))})
    assert runs == [] and report[0]['lod0_tris'] == 0


def test_run_length_cap():
    runs = M._split_runs(np.arange(30000))
    assert sum(n for _, n in runs) == 30000 and all(n * 3 <= 65535 for _, n in runs) and len(runs) == 2


def test_adjacent_copy_is_counted_not_masked(tmp_path):
    scene = build_scene(tmp_path)
    chunks = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION).section('CHNK', F.CHUNK)
    entries = [entry(0.0), entry(1.02)]
    verts = {i: merged_vertices(prop_mesh(e.position[0])) for i, e in enumerate(entries)}
    runs, report = M.find_runs(scene, entries, verts, contexts=np.full(len(chunks), 1, np.uint32))
    assert runs == [] and report[0]['adjacent_copies'] == 12 and report[0]['lod0_tris'] == 0


# --- production scenes (DS_SOURCE_ROOT game files, DS_BREAKABLE_MAPS = folder with <map>/scene.dsm) ---------

@pytest.fixture(scope='module')
def game():
    maps = os.environ.get('DS_BREAKABLE_MAPS')
    if not maps or not Path(maps).exists():
        pytest.skip('set DS_BREAKABLE_MAPS to the production maps folder')
    if not (GAME / 'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    from dsconv.gameparam import scan_gameparam
    tables, _ = scan_gameparam(GAME)
    return tables['ObjectParam'].rows, Path(maps)


@pytest.mark.parametrize('map_name', ['m10_02_00_00', 'm18_01_00_00', 'm10_01_00_00'])
def test_production_coverage(game, map_name):
    params, maps = game
    if not (maps / map_name / 'scene.dsm').exists():
        pytest.skip('scene not available')
    entries, runs, report = M.analyse_map(GAME, maps, map_name, params)
    assert all(r['lod0_tris'] > 0 for r in report.values()), [r['part'] for r in report.values() if not r['lod0_tris']]
    # the box must not cut matched triangles: outside the coincident-prop limit, nearly all vertex matches are masked
    for r in report.values():
        if not r['unresolved_tris']:
            assert r['lod0_tris'] >= 0.95 * r['vertex_lod0_tris'], r
    seen = set()
    for r in runs:
        for i in range(r.first_index, r.first_index + r.index_count, 3):
            assert (r.batch, i) not in seen
            seen.add((r.batch, i))
    assert M.summarise(entries, runs, report, 0.0)['entries'] == len(entries)
