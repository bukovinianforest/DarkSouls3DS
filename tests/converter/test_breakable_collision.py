"""Collision parts of the intact breakable props (appended to collision.dsc, collision.bvh rebuilt)."""
import os
import struct
from pathlib import Path

import pytest

from dsconv.collision_roles import update_crc
from dsconv import breakable_collision as BC, breakables as B, formats as F
from dsconv.validate import validate_bvh_bytes, validate_collision_bytes

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT / 'content/Dark Souls Remastered'))
BUNDLE = Path(os.environ.get('DS_BUNDLE_MAPS', 'build/release/missing-bundle-maps'))
MAPS = ('m10_01_00_00', 'm10_02_00_00', 'm18_01_00_00')
_cache = {}


@pytest.fixture(scope='module')
def params():
    if not (GAME / 'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    from dsconv.gameparam import scan_gameparam
    return scan_gameparam(GAME)[0]['ObjectParam'].rows


def built(params, name):
    if name not in _cache:
        from soulstruct.darksouls1r.maps import MSB
        parent = BUNDLE / name / 'collision.dsc'
        if not parent.exists():
            pytest.skip(f'no parent collision.dsc at {parent} (set DS_BUNDLE_MAPS)')
        msb = MSB.from_path(GAME / f'map/MapStudio/{name}.msb')
        entries = B.breakable_table(msb, params, B.MAP_IDS[name], obj_dir=GAME / 'obj')
        reasons = {}
        dsc, bvh, index = BC.append_breakable_parts(parent.read_bytes(), entries, GAME / 'obj', msb, reasons)
        _cache[name] = (parent.read_bytes(), entries, dsc, bvh, index, reasons)
    return _cache[name]


def part_rows(dsc):
    return F.read_collision(dsc).section('CPRT', F.COLL_PART)


def test_parts_flagged(params):
    total_no_camera = 0
    for name in MAPS:
        parent, entries, dsc, _bvh, index, reasons = built(params, name)
        rows, old_rows = part_rows(dsc), part_rows(parent)
        assert len(index) == len(entries)
        assert rows[:len(old_rows)] == old_rows                       # existing parts byte for byte
        assert set(reasons) == {i for i, k in enumerate(index) if k < 0}   # no silent gaps
        assert len(rows) == len(old_rows) + sum(k >= 0 for k in index)
        no_camera = 0
        for e, k in zip(entries, index):
            if k < 0:
                continue
            flags = rows[k][-1]
            assert rows[k][0].split(b'\0')[0].decode() == e.part_name
            assert flags & ~F.COLL_PART_NO_CAMERA == F.COLL_PART_OBJECT | F.COLL_PART_BREAKABLE
            assert bool(flags & F.COLL_PART_NO_CAMERA) == (not e.flags & B.FLAG_CAM_HIT)
            no_camera += bool(flags & F.COLL_PART_NO_CAMERA)
        assert no_camera == sum(not e.flags & B.FLAG_CAM_HIT for e, k in zip(entries, index) if k >= 0)
        total_no_camera += no_camera
        assert all(not r[-1] & F.COLL_PART_BREAKABLE for r in old_rows)
    assert total_no_camera == 14        # o1000 x5, o1001 x5, o1321 x4 (the excluded o8511 is not a part)


def test_parts_own_their_vertices(params):
    _parent, _entries, dsc, _bvh, index, _r = built(params, 'm10_02_00_00')
    c = F.read_collision(dsc)
    tris = c.section('CTRI', F.COLL_TRIANGLE)
    owner = {}
    for t in tris:
        for v in t[:3]:
            assert owner.setdefault(v, t[3]) == t[3] or t[3] not in set(index)
    for k in set(index) - {-1}:
        assert any(t[3] == k for t in tris)


def test_bvh_valid(params):
    for name in MAPS:
        _parent, _entries, dsc, bvh, _index, _r = built(params, name)
        assert validate_collision_bytes(dsc)['errors'] == []
        assert validate_bvh_bytes(bvh, dsc)['errors'] == []


def test_validator_flag_rules(params):
    parent, _entries, dsc, _bvh, index, _r = built(params, 'm10_02_00_00')
    k = next(k for k in index if k >= 0)
    off = F.read_collision(dsc).sections['CPRT'][0] + k * F.COLL_PART.size + 76

    def errors(flags):
        data = bytearray(dsc)
        struct.pack_into('<I', data, off, flags)
        update_crc(data)
        return validate_collision_bytes(bytes(data))['errors']

    obj, brk, cam = F.COLL_PART_OBJECT, F.COLL_PART_BREAKABLE, F.COLL_PART_NO_CAMERA
    assert errors(obj | brk) == [] and errors(obj | brk | cam) == []
    assert errors(brk) and errors(obj | cam) and errors(obj | F.COLL_PART_DOOR | brk) and errors(obj | brk | 64)


def test_reduce_points_is_deterministic_subset():
    import numpy as np
    from dsconv.object_collision import reduce_points
    rng = np.random.default_rng(3)
    pts = rng.normal(size=(126, 3))
    a, b = reduce_points(pts, 12), reduce_points(pts, 12)
    assert a.shape == (12, 3) and np.array_equal(a, b)
    assert all(any(np.array_equal(p, q) for q in pts) for p in a)
    assert reduce_points(pts[:5], 12).shape == (5, 3)


def test_hull_vertex_cap(params):
    from dsconv import object_collision as OC
    cache, hulls, models = {}, 0, set()
    for name in MAPS:
        _p, entries, *_ = built(params, name)
        models |= {e.model for e in entries}
    for model in sorted(models):
        physics = BC.intact_physics(GAME / 'obj', f'o{model}', cache)
        for system in physics.systems:
            for body in system.rigidBodies:
                shape = body.collidable.shape
                if OC.leaf_shape_names(shape) != ['hkpConvexVerticesShape']:
                    continue
                for v, _f, _c in OC.shape_triangles(shape, BC.MAX_HULL_VERTICES):
                    hulls += 1
                    assert len(v) <= BC.MAX_HULL_VERTICES, (model, len(v))
    assert hulls > 0 and BC.MAX_HULL_VERTICES == 12
