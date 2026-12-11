"""breakables.dbk: layout parity with breakable_format.h, packer, validate_breakables_bytes."""
import re
import struct
import zlib

import pytest

from conftest import ROOT
from dsconv import formats as F
from dsconv.validate import validate_breakables_bytes

NAN = float("nan")


def rec(entity, model=1150, debris=0, **kw):
    return F.BreakableRecord(entity, model, debris, 0, 115000000, 20, 1, 3, (1.0, 2.0, 3.0), (0, 0, 0, 1),
                             (0, 0.5, 0), (0.5, 0.5, 0.5))._replace(**kw)


def sample():
    records = [rec(1000), rec(1001, debris=F.NO_DEBRIS_MODEL), rec(1002)]
    runs = [(2, 5, 0, 6, 0), (5, 1, 3, 9, 0), (5, 2, 0, 3, 2)]
    models = [(1150, 2, 0, 0, 4096, 1)]
    pieces = [(3, 0, 0, (0, 1, 0), 0.25, 1.5), (4, 1, 0, (0, 0, 0), 0.1, 0.5)]
    return records, runs, models, pieces


def pack(records=None, runs=None, models=None, pieces=None, scene=0x11223344, coll=0x55667788):
    s = sample()
    return F.pack_breakables(1001, scene, coll, records or s[0], s[1] if runs is None else runs,
                             s[2] if models is None else models, s[3] if pieces is None else pieces)


def reseal(data: bytearray) -> bytes:
    """Recompute payload CRC so a damaged field reaches the structural checks."""
    struct.pack_into("<I", data, 36, zlib.crc32(bytes(data[40:])) & 0xFFFFFFFF)
    return bytes(data)


def test_layout_sizes_match_cpp_static_asserts():
    text = (ROOT / "src/engine/assets/breakable_format.h").read_text()
    sizes = {name: int(n) for name, n in re.findall(r"static_assert\(sizeof\((\w+)\) == (\d+)", text)}
    assert sizes == {"BreakableHeader": F.BREAKABLE_HEADER.size, "BreakableRecord": F.BREAKABLE_RECORD.size,
                     "BreakableRun": F.BREAKABLE_RUN.size, "DebrisModel": F.DEBRIS_MODEL.size,
                     "DebrisPiece": F.DEBRIS_PIECE.size}
    assert (F.BREAKABLE_HEADER.size, F.BREAKABLE_RECORD.size, F.BREAKABLE_RUN.size, F.DEBRIS_MODEL.size,
            F.DEBRIS_PIECE.size) == (40, 80, 16, 20, 24)


def test_packed_file_validates_and_derives_run_ranges():
    data = pack()
    r = validate_breakables_bytes(data)
    assert r["errors"] == [], r
    assert r["stats"]["records"] == 3 and r["stats"]["runs"] == 3
    first = [F.BREAKABLE_RECORD.unpack_from(data, 40 + i * 80)[8:10] for i in range(3)]
    assert first == [(0, 2), (2, 0), (2, 1)]  # the zero-run record sits at the end of the previous slice


def test_table_hash_covers_entity_and_model():
    a = pack()
    b = F.pack_breakables(1001, 0, 0, [rec(1000, model=1151)] + sample()[0][1:], *sample()[1:])
    assert struct.unpack_from("<I", a, 32)[0] != struct.unpack_from("<I", b, 32)[0]
    assert struct.unpack_from("<I", a, 32)[0] == F.breakable_table_hash([(1000, 1150), (1001, 1150), (1002, 1150)])


def test_empty_and_zero_run_files_validate():
    assert validate_breakables_bytes(F.pack_breakables(1801, 1, 2, [], [], [], []))["errors"] == []
    only = F.pack_breakables(1801, 1, 2, [rec(5, debris=F.NO_DEBRIS_MODEL)], [], [], [])
    assert validate_breakables_bytes(only)["errors"] == []


def test_packer_rejects_unsorted_runs():
    with pytest.raises(F.FormatError):
        pack(runs=[(5, 1, 3, 9, 0), (2, 5, 0, 6, 0), (5, 2, 0, 3, 2)])


@pytest.mark.parametrize("mutate,needle", [
    (lambda b: b.__setitem__(60, b[60] ^ 1), "payload CRC"),
    (lambda b: b.__setitem__(0, 0), "bad magic"),
    (lambda b: b.__setitem__(slice(40 + 20, 40 + 24), struct.pack("<I", 3)), "record 0"),   # first_run
])
def test_damage_is_reported(mutate, needle):
    data = bytearray(pack())
    mutate(data)
    err = validate_breakables_bytes(reseal(data) if "CRC" not in needle else bytes(data))["errors"]
    assert any(needle in e for e in err), err


def damaged(offset, fmt, value):
    data = bytearray(pack())
    struct.pack_into(fmt, data, offset, value)
    return validate_breakables_bytes(reseal(data))["errors"]


def test_structural_checks():
    runs0 = 40 + 3 * 80
    assert any("breakable 3" in e for e in damaged(runs0 + 16 + 14, "<H", 3))      # run 1 owner out of range
    assert any("not whole triangles" in e for e in damaged(runs0 + 12, "<H", 5))   # index_count
    assert any("debris model" in e for e in damaged(40 + 6, "<H", 1))              # debris_model
    assert any("unknown flags" in e for e in damaged(40 + 19, "<B", 8))
    assert any("non-finite" in e for e in damaged(40 + 28, "<f", NAN))             # position[0]
    models0 = runs0 + 3 * 16
    assert any("pieces" in e for e in damaged(models0 + 2, "<H", 3))               # piece range
    assert any("non-finite" in e for e in damaged(models0 + 20 + 12, "<f", float("inf")))


def test_scene_checks(fixture_dir):
    scene = (fixture_dir / "scene.dsm").read_bytes()
    coll = (fixture_dir / "collision.dsc").read_bytes()
    c = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks, batches = c.section("CELL", F.CELL), c.section("CHNK", F.CHUNK), c.section("BTCH", F.BATCH)
    ch = chunks[0]
    cell, bi = ch[16], ch[17]
    count = batches[bi][6]
    scene_crc, coll_crc = F.FILE_HEADER.unpack_from(scene)[7], F.FILE_HEADER.unpack_from(coll)[7]
    one = [rec(1, debris=F.NO_DEBRIS_MODEL)]

    def check(runs, sc=scene_crc, cc=coll_crc):
        return validate_breakables_bytes(F.pack_breakables(1001, sc, cc, one, runs, [], []), scene, coll)["errors"]

    assert check([(cell, bi, 0, count, 0)]) == []
    assert any("exceed" in e for e in check([(cell, bi, 0, count + 3, 0)]))
    assert any("batch" in e for e in check([(cell, len(batches), 0, 3, 0)]))
    assert any("cell" in e for e in check([(len(cells), bi, 0, 3, 0)]))
    assert any("scene_meta_crc32" in e for e in check([(cell, bi, 0, 3, 0)], sc=scene_crc ^ 1))
    assert any("collision_crc32" in e for e in check([(cell, bi, 0, 3, 0)], cc=coll_crc ^ 1))
