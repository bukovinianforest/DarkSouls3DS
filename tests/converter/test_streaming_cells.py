"""Real converted Burg geometry: repacking must not simplify or reindex surfaces."""
import hashlib
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.streaming_cells import split_streaming_cells


@pytest.fixture(scope='module')
def source():
    path = os.environ.get('DS_BURG_SCENE')
    if not path:
        pytest.skip('DS_BURG_SCENE must identify the immutable converted Burg scene')
    return Path(path).read_bytes()


@pytest.fixture(scope='module', params=[920672, 1 << 20])
def result(source, request):
    return split_streaming_cells(source, request.param)


def batch_payloads(data):
    s = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks, batches = s.section('CELL', F.CELL), s.section('CHNK', F.CHUNK), s.section('BTCH', F.BATCH)
    result = []
    for ch in chunks:
        c = cells[ch[16]]
        for lod in (0, 1):
            first, count = ch[17:19] if lod == 0 else ch[23:25]
            for b in batches[first:first + count]:
                base = c[3 + lod]
                vertices = data[base + b[3]:base + b[3] + b[4] * F.VERTEX_STRIDE[b[1]]]
                indices = data[base + b[5]:base + b[5] + b[6] * 2]
                result.append((b[:3], b[4], b[6:], hashlib.sha256(vertices).digest(), hashlib.sha256(indices).digest()))
    return result


def test_real_burg_preserves_every_batch_vertex_index_material_and_draw_owner(source, result):
    converted, report = result
    assert report['changed'] and report['after_cells'] > report['before_cells']
    before, after = (F.read_container(d, F.SCENE_MAGIC, F.SCENE_VERSION) for d in (source, converted))
    assert batch_payloads(source) == batch_payloads(converted)
    for tag in ('INFO', 'TEXT', 'MATL', 'ENVL', 'PART', 'ENTS'):
        assert before.section(tag) == after.section(tag)
    for a, b in zip(before.section('CHNK', F.CHUNK), after.section('CHNK', F.CHUNK)):
        assert a[:16] == b[:16] and a[17:] == b[17:]
    old, new = before.section('CELL', F.CELL), after.section('CELL', F.CELL)
    assert len(before.section('CHNK', F.CHUNK)) == len(after.section('CHNK', F.CHUNK))
    for entry, cell in zip(report['cells'], new):
        original = old[entry['old']]
        assert cell[:3] == original[:3] and cell[11:17] == original[11:17]
        if not cell[2] & F.CELL_ALWAYS_LOADED:
            assert max(cell[5:7]) <= report['cap']
    # The historically failing real cell is split; its chunks remain present in order.
    failing = [r for r in report['cells'] if max(old[r['old']][5:7]) > report['cap'] and not r['always_loaded']]
    assert failing
    assert sum(c[5] + c[6] for c in new) <= sum(c[5] + c[6] for c in old) + 16 * (len(new)-len(old))


def test_repacking_is_deterministic_and_idempotent(source, result):
    converted, report = result
    assert split_streaming_cells(source, report['cap']) == result
    again, identity = split_streaming_cells(converted, report['cap'])
    assert again == converted and not identity['changed']


def test_no_split_keeps_original_file_byte_identical(source):
    converted, report = split_streaming_cells(source, 1 << 30)
    assert converted == source and not report['changed']


def test_oversized_single_chunk_rejects_without_geometry_loss(source):
    with pytest.raises(ValueError, match='chunk .* exceeds cap'):
        split_streaming_cells(source, 16)


def test_corrupt_input_is_not_repacked(source):
    data = bytearray(source)
    data[-32] ^= 0x80
    with pytest.raises(ValueError, match='invalid input scene'):
        split_streaming_cells(bytes(data), 1 << 20)


@pytest.mark.parametrize('cap', [0, -16, 17])
def test_invalid_cap_rejects(cap):
    with pytest.raises(ValueError, match='16-byte aligned'):
        split_streaming_cells(b'', cap)


def test_unknown_header_flags_are_not_silently_discarded(source):
    data = bytearray(source)
    header = list(F.FILE_HEADER.unpack_from(data))
    header[8] = 1
    F.FILE_HEADER.pack_into(data, 0, *header)
    with pytest.raises(ValueError, match='header flags'):
        split_streaming_cells(bytes(data), 1 << 20)


def test_visibility_owners_preserve_geometry_and_reduce_bridge_demand(source):
    converted, report = split_streaming_cells(source, 1 << 30, per_chunk=True)
    before, after = (F.read_container(d, F.SCENE_MAGIC, F.SCENE_VERSION) for d in (source, converted))
    assert report['changed'] and report['per_chunk']
    assert batch_payloads(source) == batch_payloads(converted)
    for tag in ('INFO','TEXT','MATL','ENVL','PART','ENTS'):
        assert before.section(tag)==after.section(tag)
    for a,b in zip(before.section('CHNK',F.CHUNK),after.section('CHNK',F.CHUNK)):
        assert a[:16]==b[:16] and a[17:]==b[17:]
    for cell in after.section('CELL',F.CELL):
        if not cell[2]&F.CELL_ALWAYS_LOADED:assert cell[18]==1
    again, identity=split_streaming_cells(converted,1<<30,per_chunk=True)
    assert again==converted and not identity['changed']
