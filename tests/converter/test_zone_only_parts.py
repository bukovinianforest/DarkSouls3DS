"""Zone-only collision parts: GroupSwitch planes (MSB hit filter 17) that only switch visible map groups."""
import os
import struct
from pathlib import Path

import pytest

from dsconv import collision as C, formats as F
from dsconv.collision_roles import update_crc
from dsconv.validate import validate_collision_bytes

BASE = os.environ.get('DS_LIFT_BASE')
LIFT_PARTS = {'h0118B2_0000', 'h7015B2_0000', 'h7016B2_0000', 'h7017B2_0000', 'h7019B2_0000'}


def test_source_filter_flags_zone_only():
    assert C.source_filter_flags(17) == 4 | (17 << 8) | 32 == F.COLL_PART_ZONE_ONLY | 4 | (17 << 8)
    assert F.COLL_PART_ZONE_ONLY == 32
    assert not C.source_filter_flags(8) & F.COLL_PART_ZONE_ONLY
    assert C.source_filter_flags(0) == 4


def _blob(flags):
    data = C.CollisionData()
    import numpy as np
    data.vertices = np.array([[0, 0, 0], [1, 0, 0], [0, 0, 1]], np.float32)
    data.triangles = np.array([[0, 1, 2]], np.uint32)
    data.tri_part = np.zeros(1, np.uint16)
    data.tri_material = np.zeros(1, np.uint8)
    data.tri_flags = np.ones(1, np.uint8)
    data.parts = [C.CollisionPart('p', [0] * 4, [0] * 4, None, np.zeros(3, np.float32), np.ones(3, np.float32), flags)]
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        path = Path(d) / 'collision.dsc'
        C.write_collision(data, {}, path)
        return path.read_bytes()


def test_validator_zone_only_rules():
    def errors(flags):
        return validate_collision_bytes(_blob(flags))['errors']
    assert errors(4 | (17 << 8) | 32) == []
    assert any('zone-only needs source filter 17' in e for e in errors(4 | (8 << 8) | 32))
    assert errors(1 | 32)
    assert errors(32)
    assert errors(4 | (8 << 8) | 64) == []  # a part borrowed from the neighbour map
    assert errors(4 | (17 << 8) | 128) == []  # a floor of the other zone of a divided map
    assert errors(4 | (17 << 8) | 1 << 16)


def _lift_dsc():
    if not BASE:
        pytest.skip('set DS_LIFT_BASE to a converted bundle root')
    path = Path(BASE) / 'maps/m10_02_00_00/collision.dsc'
    if not path.exists():
        pytest.skip(f'no {path}')
    return path.read_bytes()


def test_mark_zone_only_on_lift_shaft():
    blob = _lift_dsc()
    marked = C.mark_zone_only(blob)
    assert marked != blob
    rows = F.read_collision(marked).section('CPRT', F.COLL_PART)
    old = F.read_collision(blob).section('CPRT', F.COLL_PART)
    flagged = {r[0].split(b'\0')[0].decode() for r in rows if r[-1] & F.COLL_PART_ZONE_ONLY}
    assert flagged == LIFT_PARTS
    for r, o in zip(rows, old):
        if r[-1] & F.COLL_PART_ZONE_ONLY:
            assert (r[-1] >> 8) & 0xff == 17 and r[-1] & F.COLL_PART_SOURCE_FILTER
        assert r[:-1] == o[:-1] and r[-1] & ~F.COLL_PART_ZONE_ONLY == o[-1]
    assert validate_collision_bytes(marked)['errors'] == []
    assert C.mark_zone_only(marked) == marked   # idempotent
