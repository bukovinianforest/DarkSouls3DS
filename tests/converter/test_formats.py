"""Binary format: layout parity with the C++ header, container checks, corruption handling."""
import re
import struct
import zlib

import pytest

from conftest import ROOT
from dsconv import formats as F
from dsconv.bvh import build_bvh
from dsconv.validate import validate_bvh_bytes, validate_collision_bytes, validate_scene_bytes

HEADER = (ROOT / "src" / "engine" / "assets" / "dsm_format.h").read_text()


@pytest.mark.parametrize("cname,pystruct", [
    ("FileHeader", F.FILE_HEADER), ("SectionEntry", F.SECTION_ENTRY), ("MapInfo", F.MAP_INFO),
    ("TextureEntry", F.TEXTURE_ENTRY), ("Material", F.MATERIAL), ("EnvLight", F.ENV_LIGHT), ("Cell", F.CELL),
    ("Chunk", F.CHUNK), ("Batch", F.BATCH), ("Part", F.PART), ("Entity", F.ENTITY),
    ("CollisionInfo", F.COLLISION_INFO), ("CollTriangle", F.COLL_TRIANGLE), ("CollPart", F.COLL_PART),
    ("NavTriangle", F.NAV_TRIANGLE), ("BvhHeader", F.BVH_HEADER), ("BvhNode", F.BVH_NODE),
    ("CutsceneCameraHeader", F.CUTSCENE_CAMERA_HEADER),
    ("CutsceneCameraTrack", F.CUTSCENE_CAMERA_TRACK),
    ("CutsceneCameraTransform", F.CUTSCENE_CAMERA_TRANSFORM),
    ("CutsceneCameraFov", F.CUTSCENE_CAMERA_FOV),
])
def test_struct_sizes_match_cpp_static_asserts(cname, pystruct):
    m = re.search(rf"static_assert\(sizeof\({cname}\) == (\d+)", HEADER)
    assert m, f"no static_assert for {cname}"
    assert pystruct.size == int(m.group(1))


def test_versions_match_cpp():
    assert f"kCutsceneCameraMagic = fourcc('D', 'C', 'C', '1')" in HEADER
    assert F.CUTSCENE_CAMERA_MAGIC == F.fourcc("DCC1")
    assert f"kSceneVersion = {F.SCENE_VERSION};" in HEADER
    assert f"kCollisionVersion = {F.COLLISION_VERSION};" in HEADER
    assert f"kBvhVersion = {F.BVH_VERSION};" in HEADER
    assert f"kCutsceneCameraVersion = {F.CUTSCENE_CAMERA_VERSION};" in HEADER
    assert "kBvhLeafBit = 0x80000000u" in HEADER and F.BVH_LEAF_BIT == 0x80000000


def _container():
    w = F.ContainerWriter(F.SCENE_MAGIC, F.SCENE_VERSION)
    w.add_section("INFO", b"\x01" * 12, 3)
    w.add_section("TEXT", b"\x02" * 5, 1)  # unaligned length: next section must still be aligned
    w.add_section("MATL", b"\x03" * 8, 2)
    w.add_blob(b"blob-data")
    return w.build()


def test_container_roundtrip_alignment():
    data = _container()
    c = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    for tag, (off, size, count) in c.sections.items():
        assert off % 4 == 0
    assert data[c.sections["MATL"][0]:c.sections["MATL"][0] + 8] == b"\x03" * 8
    assert c.meta_end % 4 == 0
    assert len(data) % 4 == 0


@pytest.mark.parametrize("mutate,msg", [
    (lambda d: b"XXXX" + d[4:], "bad magic"),
    (lambda d: d[:4] + struct.pack("<H", 99) + d[6:], "unsupported version"),
    (lambda d: d[:-4], "file_size"),
    (lambda d: d[:40] + bytes([d[40] ^ 0xFF]) + d[41:], "CRC"),
])
def test_container_rejects_corruption(mutate, msg):
    with pytest.raises(F.FormatError, match=msg):
        F.read_container(mutate(_container()), F.SCENE_MAGIC, F.SCENE_VERSION)


def test_section_out_of_bounds_detected():
    data = bytearray(_container())
    # Point the first section past meta_end and fix the CRC so only the bounds check can catch it.
    F.SECTION_ENTRY.pack_into(data, F.FILE_HEADER.size, F.fourcc("INFO"), 4096, 12, 3)
    hdr = list(F.FILE_HEADER.unpack_from(data, 0))
    hdr[7] = zlib.crc32(bytes(data[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(data, 0, *hdr)
    with pytest.raises(F.FormatError, match="out of bounds"):
        F.read_container(bytes(data), F.SCENE_MAGIC, F.SCENE_VERSION)


def test_t3x_header_parse():
    # u16 subtextures, bits: w=log2(256)-3=5, h=log2(64)-3=3, format ETC1, 2 extra mip levels
    hdr = struct.pack("<HBBB", 1, 5 | (3 << 3), F.GPU_ETC1, 2)
    info = F.parse_t3x_header(hdr)
    assert (info["width"], info["height"], info["format"], info["mip_levels"]) == (256, 64, F.GPU_ETC1, 3)


def test_fixture_validates(fixture_dir):
    s = validate_scene_bytes((fixture_dir / "scene.dsm").read_bytes())
    assert s["errors"] == []
    assert s["stats"]["triangles"] == 48
    c = validate_collision_bytes((fixture_dir / "collision.dsc").read_bytes(), s["stats"]["env_lights"])
    assert c["errors"] == []


def _cells(data):
    c = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    return c, c.section("CELL", F.CELL)


def _seal(data):
    hdr = list(F.FILE_HEADER.unpack_from(data, 0))
    hdr[7] = zlib.crc32(bytes(data[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(data, 0, *hdr)


def test_blob_corruption_is_reported(fixture_dir):
    data = bytearray((fixture_dir / "scene.dsm").read_bytes())
    _, cells = _cells(bytes(data))
    off = cells[0][3]
    data[off] ^= 0x5A
    errors = validate_scene_bytes(bytes(data))["errors"]
    assert any("CRC" in e for e in errors)


def test_out_of_range_index_is_reported(fixture_dir):
    data = bytearray((fixture_dir / "scene.dsm").read_bytes())
    c, cells = _cells(bytes(data))
    batches = c.section("BTCH", F.BATCH)
    b0 = batches[0]
    cell = cells[0]
    blob_off = cell[3 + b0[2]]
    data[blob_off + b0[5]:blob_off + b0[5] + 2] = struct.pack("<H", 0xFFFF)
    # Re-seal the blob CRC so the index check (not the CRC) has to catch it.
    blob = bytes(data[blob_off:blob_off + cell[5 + b0[2]]])
    rec = list(cell)
    rec[7 + b0[2]] = zlib.crc32(blob) & 0xFFFFFFFF
    F.CELL.pack_into(data, c.sections["CELL"][0], *rec)
    _seal(data)
    errors = validate_scene_bytes(bytes(data))["errors"]
    assert any("index" in e for e in errors), errors


def test_fixture_is_deterministic(tmp_path):
    import make_fixture
    make_fixture.build(tmp_path / "a")
    make_fixture.build(tmp_path / "b")
    for name in ("scene.dsm", "collision.dsc", "collision.bvh"):
        assert (tmp_path / "a" / name).read_bytes() == (tmp_path / "b" / name).read_bytes()


def _reseal(data: bytearray) -> bytes:
    hdr = list(F.FILE_HEADER.unpack_from(data, 0))
    hdr[7] = zlib.crc32(bytes(data[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(data, 0, *hdr)
    return bytes(data)


def test_bvh_builds_and_validates(fixture_dir):
    dsc = (fixture_dir / "collision.dsc").read_bytes()
    bvh = (fixture_dir / "collision.bvh").read_bytes()
    r = validate_bvh_bytes(bvh, dsc)
    assert r["errors"] == [], r["errors"]
    assert r["stats"]["nodes"] >= 1
    blob, stats = build_bvh(dsc, leaf_size=8)  # other leaf sizes are valid too
    assert validate_bvh_bytes(blob, dsc)["errors"] == []
    assert stats["nodes"] <= r["stats"]["nodes"]


@pytest.mark.parametrize("count", [5, 37, 129, 1000])
def test_bvh_leaves_are_full(tmp_path, count):
    """Leaf-aligned split: ceil(n / leaf) leaves, all full but the last, so 2 * leaves - 1 nodes (a median split
    gives about twice the nodes past a power of two: 761 KiB more on the Burg)."""
    import numpy as np
    from dsconv import collision as C
    coll = C.CollisionData()
    xs = np.arange(count, dtype=np.float32) * 0.5  # a strip of floor quads' halves along x, one triangle each
    coll.vertices = np.stack([np.stack([xs, np.zeros(count), np.zeros(count)], 1),
                              np.stack([xs + 0.4, np.zeros(count), np.zeros(count)], 1),
                              np.stack([xs, np.zeros(count), np.full(count, 0.4)], 1)], 1).reshape(-1, 3).astype(np.float32)
    coll.triangles = np.arange(3 * count, dtype=np.uint32).reshape(-1, 3)[:, [0, 2, 1]]
    coll.tri_part = np.zeros(count, np.uint16)
    coll.tri_material = np.zeros(count, np.uint8)
    coll.tri_flags = np.ones(count, np.uint8)
    coll.parts = [C.CollisionPart("h0000B0", [1, 0, 0, 0], [0] * 4, 10, coll.vertices.min(0), coll.vertices.max(0))]
    C.write_collision(coll, {10: 0}, tmp_path / "collision.dsc")
    dsc = (tmp_path / "collision.dsc").read_bytes()
    for leaf in (4, 8):
        blob, stats = build_bvh(dsc, leaf_size=leaf)
        assert validate_bvh_bytes(blob, dsc)["errors"] == []
        leaves = -(-count // leaf)
        assert stats["nodes"] == 2 * leaves - 1, (leaf, stats)
        c = F.read_container(blob, F.BVH_MAGIC, F.BVH_VERSION)
        sizes = [(n[6] >> 24) & 0x7f for n in c.section("BVHN", F.BVH_NODE) if n[6] & F.BVH_LEAF_BIT]
        assert sum(sizes) == count and sum(s != leaf for s in sizes) <= 1, sizes


def test_bvh_mismatch_and_corruption_are_reported(fixture_dir):
    dsc = (fixture_dir / "collision.dsc").read_bytes()
    bvh = (fixture_dir / "collision.bvh").read_bytes()
    c = F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION)
    # stale: built for a different collision.dsc (one vertex moved, container resealed)
    d = F.read_container(dsc, F.COLLISION_MAGIC, F.COLLISION_VERSION)
    other = bytearray(dsc)
    v0 = d.sections["CVTX"][0]
    struct.pack_into("<f", other, v0, struct.unpack_from("<f", other, v0)[0] + 0.5)
    assert any("does not belong" in e for e in validate_bvh_bytes(bvh, _reseal(other))["errors"])
    # CRC
    flipped = bytearray(bvh)
    flipped[c.sections["BVHN"][0] + 1] ^= 0x10
    assert any("CRC" in e for e in validate_bvh_bytes(bytes(flipped), dsc)["errors"])
    # resealed structural damage: duplicated triangle, shrunk leaf, future version
    t0 = c.sections["BVHT"][0]
    dup = bytearray(bvh)
    if c.sections["BVHT"][2] > 1:
        dup[t0 + 4:t0 + 8] = dup[t0:t0 + 4]
        assert validate_bvh_bytes(_reseal(dup), dsc)["errors"]
    n0, nn = c.sections["BVHN"][0], c.sections["BVHN"][2]
    nodes = [F.BVH_NODE.unpack_from(bvh, n0 + i * F.BVH_NODE.size) for i in range(nn)]
    leaf = next(i for i, n in enumerate(nodes) if n[6] & F.BVH_LEAF_BIT)
    shrunk = bytearray(bvh)
    n = list(nodes[leaf])
    n[3:6] = n[0:3]
    F.BVH_NODE.pack_into(shrunk, n0 + leaf * F.BVH_NODE.size, *n)
    assert any("contain" in e for e in validate_bvh_bytes(_reseal(shrunk), dsc)["errors"])
    future = bytearray(bvh)
    struct.pack_into("<H", future, 4, F.BVH_VERSION + 1)
    assert any("version" in e for e in validate_bvh_bytes(bytes(future), dsc)["errors"])


def test_a_swaying_vertex_needs_a_swaying_material(fixture_dir):
    """The fourth byte of a normal moves the vertex of a plant and is 0 everywhere else (docs/FORMAT.md, "Plants")."""
    data = bytearray((fixture_dir / "scene.dsm").read_bytes())
    c, cells = _cells(bytes(data))
    batches, materials, chunk = c.section("BTCH", F.BATCH), c.section("MATL", F.MATERIAL), c.section("CHNK", F.CHUNK)[0]
    b = batches[chunk[17]]                               # the first near batch
    for v in range(b[4]):
        data[cells[chunk[16]][3] + b[3] + v * F.VERTEX_STRIDE[b[1]] + 11] = 9
    assert any("sway of vertices" in e for e in validate_scene_bytes(bytes(data))["errors"])
    at = c.sections["MATL"][0] + b[0] * F.MATERIAL.size
    for word, known in ((F.SWAY_MOVES | F.SWAY_VERTICAL | 7, True), (0x40, False), (3, False)):
        F.MATERIAL.pack_into(data, at, *materials[b[0]][:7], word, *materials[b[0]][8:])
        _seal(data)
        errors = validate_scene_bytes(bytes(data))["errors"]
        assert any("sway" in e for e in errors) != known, errors
