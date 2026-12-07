"""LOD1 guard: a guarded chunk's far LOD becomes its LOD0 bytes; nothing else changes."""
import hashlib
import os
from pathlib import Path

import pytest
from dsconv import formats as F
from dsconv import lod1_guard as G


def lod_payloads(data):
    """Per chunk and LOD: (material, vertex format, vertex count, index count, vertex sha, index sha) per batch."""
    s = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks, batches = s.section('CELL', F.CELL), s.section('CHNK', F.CHUNK), s.section('BTCH', F.BATCH)
    result = []
    for ch in chunks:
        c = cells[ch[16]]
        per_lod = []
        for lod in (0, 1):
            first, count = ch[17:19] if lod == 0 else ch[23:25]
            rows = []
            for b in batches[first:first + count]:
                base = c[3 + lod]
                vertices = data[base + b[3]:base + b[3] + b[4] * F.VERTEX_STRIDE[b[1]]]
                indices = data[base + b[5]:base + b[5] + b[6] * 2]
                rows.append((b[0], b[1], b[4], b[6], *b[7:], hashlib.sha256(vertices).digest(),
                             hashlib.sha256(indices).digest()))
            per_lod.append(rows)
        result.append(per_lod)
    return result


def check_guarded(before_data, after_data, guarded):
    before, after = (F.read_container(d, F.SCENE_MAGIC, F.SCENE_VERSION) for d in (before_data, after_data))
    for tag in before.sections:
        if tag not in ('CELL', 'CHNK', 'BTCH'):
            assert before.section(tag) == after.section(tag), tag
    old, new = lod_payloads(before_data), lod_payloads(after_data)
    for ci, (a, b) in enumerate(zip(old, new, strict=True)):
        assert a[0] == b[0]
        assert b[1] == (a[0] if ci in guarded else a[1])
    for a, b in zip(before.section('CHNK', F.CHUNK), after.section('CHNK', F.CHUNK)):
        assert a[:17] == b[:17] and a[18:23] == b[18:23]
    old_cells, new_cells = before.section('CELL', F.CELL), after.section('CELL', F.CELL)
    touched = {before.section('CHNK', F.CHUNK)[ci][16] for ci in guarded}
    for i, (a, b) in enumerate(zip(old_cells, new_cells, strict=True)):
        assert a[:3] == b[:3] and a[5] == b[5] and a[7] == b[7] and a[9] == b[9] and a[11:] == b[11:]
        lod0 = lambda d, c: d[c[3]:c[3] + c[5]]  # noqa: E731
        assert lod0(before_data, a) == lod0(after_data, b)
        if i not in touched:
            assert a[6] == b[6] and a[8] == b[8] and a[10] == b[10]


@pytest.fixture(scope='module')
def fixture_scene(fixture_dir):
    return (fixture_dir / 'scene.dsm').read_bytes()


def test_fixture_rewrite_copies_lod0_into_lod1(fixture_scene):
    s = F.read_container(fixture_scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    chunks, cells = s.section('CHNK', F.CHUNK), s.section('CELL', F.CELL)
    candidates = [ci for ci, ch in enumerate(chunks) if ch[18] and ch[20] != F.CAT_BACKGROUND
                  and not cells[ch[16]][2] & G.CELL_REQUIRED_COVERAGE]
    assert candidates
    guarded = {candidates[0], candidates[-1]}
    result, report = G.rewrite(fixture_scene, guarded)
    check_guarded(fixture_scene, result, guarded)
    assert report['batches_after'] - report['batches_before'] == sum(
        chunks[ci][18] - chunks[ci][24] for ci in guarded)
    assert G.rewrite(result, guarded)[0] == result  # idempotent once LOD1 is LOD0


def test_fixture_measure_and_no_op(fixture_scene):
    rows = G.measure(fixture_scene)
    assert len(rows) == len(F.read_container(fixture_scene, F.SCENE_MAGIC, F.SCENE_VERSION).section('CHNK', F.CHUNK))
    result, report = G.guard_scene(fixture_scene)
    assert report['chunks_guarded'] == sum(r['guard'] for r in rows)
    if not report['chunks_guarded']:
        assert result == fixture_scene


def test_refuses_required_and_background_chunks(fixture_scene):
    s = F.read_container(fixture_scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    background = [ci for ci, ch in enumerate(s.section('CHNK', F.CHUNK)) if ch[20] == F.CAT_BACKGROUND]
    if not background:
        pytest.skip('fixture has no background chunk')
    with pytest.raises(ValueError, match='not guarded'):
        G.rewrite(fixture_scene, {background[0]})


def test_gap_metric_sees_a_missing_half():
    import numpy as np
    quad = np.array([[[0, 0, 0], [4, 0, 0], [4, 0, 4]], [[0, 0, 0], [4, 0, 4], [0, 0, 4]]], dtype=float)
    a = G.triangle_areas(quad)
    samples = G.surface_samples(quad, a, 0.1, 10_000)
    assert len(samples) >= 16 / 0.01 * 0.9
    half = quad[:1]
    from scipy.spatial import cKDTree
    target = np.concatenate([G.surface_samples(half, G.triangle_areas(half), G.TARGET_SPACING_M, 10 ** 6),
                             half.reshape(-1, 3)])
    dist, _ = cKDTree(target).query(samples, k=1, distance_upper_bound=G.GAP_M)
    lost = 16 * float(np.isinf(dist).mean())
    assert 6.5 < lost < 8.0  # half of the 16 m^2 quad, minus the GAP_M band along the diagonal


@pytest.fixture(scope='module')
def burg():
    path = os.environ.get('DS_BURG_SCENE')
    if not path:
        pytest.skip('DS_BURG_SCENE must identify the immutable converted Burg scene')
    return Path(path).read_bytes()


def test_real_burg(burg):
    result, report = G.guard_scene(burg)
    guarded = {r['chunk'] for r in report['guarded']}
    assert guarded and report['required_coverage_bytes_after'] == report['required_coverage_bytes_before']
    assert report['lost_m2_after'] < 0.2 * report['lost_m2_before']
    assert report['lod1_bytes_after'] < 1.05 * report['lod1_bytes_before']
    check_guarded(burg, result, guarded)
